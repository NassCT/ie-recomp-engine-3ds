//! Function discovery by recursive descent.
//!
//! Starting from the entry point, decodes each function's reachable instructions, queues
//! direct call targets as new functions, and records everything the recompiler can't
//! handle yet (undecodable instructions, unresolved indirect jumps, ARM/Thumb conflicts).

use crate::image::Image;
use crate::insn::*;
use crate::{arm, thumb};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

pub struct Function {
    pub entry: u32,
    pub thumb: bool,
    pub insns: BTreeMap<u32, Insn>,
    /// Indirect jumps resolved as jump tables: (jump address, targets).
    pub jump_tables: Vec<(u32, Vec<u32>)>,
    /// Reaches a return, or an exit we can't follow (so must be assumed to return).
    pub exits: bool,
    /// Functions this one tail-calls; it returns if any of them does.
    pub tail_calls: Vec<u32>,
    /// `bx rN` / `blx rN` whose register value discovery worked out.
    pub resolved: BTreeMap<u32, Resolved>,
    /// Computed jumps made with LR set to a constant first (`add lr, pc, #n; add pc, ...`):
    /// calls that resume at that address. Site -> resume address.
    pub manual_calls: BTreeMap<u32, u32>,
}

#[derive(Clone, Copy, Debug)]
pub enum Resolved {
    /// The register holds this constant (bit 0 set for Thumb).
    Target(u32),
    /// The register holds a return address popped from the stack.
    Return,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub enum IssueKind {
    /// Reached an encoding the decoder rejects (data, or a noreturn call we fell through).
    Undecodable,
    /// Non-return write to PC that isn't a recognized jump table.
    IndirectJump,
    /// A branch target outside .text.
    TargetOutsideText,
    /// The same address was reached as both ARM and Thumb.
    ModeConflict,
}

pub struct Issue {
    pub kind: IssueKind,
    pub addr: u32,
    pub function: u32,
}

/// A pointer-seeded candidate dropped because exploring it hit a problem.
pub struct Rejection {
    pub entry: u32,
    pub thumb: bool,
    pub kind: IssueKind,
    pub at: u32,
}

pub struct Analysis {
    pub functions: BTreeMap<u32, Function>,
    pub issues: Vec<Issue>,
    pub rejections: Vec<Rejection>,
    /// Words in .text loaded as data (literal pools, jump table entries).
    pub data_words: BTreeSet<u32>,
    /// Addresses in .text computed PC-relatively (`add rX, pc, #imm`), possibly code.
    pub pc_relative: BTreeSet<u32>,
    /// Call targets that are `pops_caller` helpers.
    pub pops_caller: BTreeSet<u32>,
}

/// ARM compiler runtime helpers (the RVCT floating-point exception handler) that take an
/// inline argument word after the `bl` (`ldr rX, [lr], #4`), pop the *caller's* saved
/// registers, and then either jump into small stubs just past that word (`bx r12` to
/// lr + 4k) or return straight to the caller's caller. To the caller, such a call never
/// returns: its path ends at the `bl`, and the stubs are separate frameless functions.
pub fn pops_caller(image: &Image, target: u32, thumb: bool) -> bool {
    !thumb
        && image.u32(target).and_then(|w| arm::decode(target, w)).is_some_and(|i| {
            matches!(
                i.op,
                Op::Mem {
                    load: true,
                    size: MemSize::Word,
                    addr: MemAddr::Base { rn: LR, offset: MemOffset::Imm(4), add: true, pre_index: false, .. },
                    ..
                }
            )
        })
}

/// Stubs a `pops_caller` helper may return into after the call at `site`.
const POPS_CALLER_STUBS: u32 = 4;

/// Rejection sets are keyed by address and mode: the same bytes can fail as ARM yet be a
/// real Thumb function.
fn key(addr: u32, thumb: bool) -> u32 {
    addr | thumb as u32
}

/// Thumb `push {.., lr}` (0xB5xx).
fn is_thumb_push_lr(hw: Option<u16>) -> bool {
    hw.is_some_and(|h| h & 0xFF00 == 0xB500)
}

fn is_push_lr(insn: Option<Insn>) -> bool {
    insn.is_some_and(|i| {
        i.cond == Cond::Al
            && matches!(i.op, Op::Multi { load: false, rn: SP, regs, writeback: true, .. } if regs & (1 << LR) != 0)
    })
}

pub(crate) enum Value {
    Const(u32),
    /// Loaded from the stack by a pop: in practice a saved return address.
    Popped,
}

/// How an instruction affects control flow.
pub(crate) enum Flow {
    Next,
    /// Conditional or unconditional jump inside the function (`also_next`: conditional).
    Jump {
        target: u32,
        also_next: bool,
    },
    Call {
        target: u32,
        thumb: bool,
    },
    IndirectCall,
    Return {
        also_next: bool,
    },
    IndirectJump {
        also_next: bool,
    },
    Stop,
}

fn writes_pc(op: &Op) -> bool {
    match op {
        Op::DataProc { op, rd, .. } => *rd == PC && !op.is_test(),
        Op::Mem { load: true, rt, .. } => *rt == PC,
        Op::Multi { load: true, regs, .. } => regs & (1 << PC) != 0,
        _ => false,
    }
}

pub(crate) fn flow(insn: &Insn) -> Flow {
    let conditional = insn.cond != Cond::Al;
    match insn.op {
        Op::Branch {
            target,
            link: true,
            exchange,
        } => Flow::Call {
            target,
            thumb: insn.thumb ^ exchange,
        },
        Op::Branch {
            target, link: false, ..
        } => Flow::Jump {
            target,
            also_next: conditional,
        },
        Op::BranchReg { link: true, .. } => Flow::IndirectCall,
        Op::BranchReg { rm: LR, link: false } => Flow::Return { also_next: conditional },
        Op::BranchReg { .. } => Flow::IndirectJump { also_next: conditional },
        Op::Udf | Op::Bkpt(_) => Flow::Stop,
        // svcExitProcess and svcBreak don't come back
        Op::Svc(0x03 | 0x3C) if !conditional => Flow::Stop,
        ref op if writes_pc(op) => {
            let is_return = match op {
                Op::DataProc {
                    op: DpOp::Mov,
                    op2: Operand2::Reg(s),
                    ..
                } => s.rm == LR && s.amount == ShiftAmount::Imm(0) && s.kind == ShiftKind::Lsl,
                Op::Multi { rn, mode, psr, .. } => *rn == SP && *mode == BlockMode::Ia && !*psr,
                Op::Mem {
                    addr:
                        MemAddr::Base {
                            rn: SP,
                            add: true,
                            pre_index: false,
                            ..
                        },
                    ..
                } => true,
                _ => false,
            };
            if is_return {
                Flow::Return { also_next: conditional }
            } else {
                Flow::IndirectJump { also_next: conditional }
            }
        }
        _ => Flow::Next,
    }
}

pub struct Discoverer<'a> {
    image: &'a Image,
    analysis: Analysis,
    /// (entry, thumb) reached from the entry point by direct calls; always explored first.
    trusted: Vec<(u32, bool)>,
    /// (entry, thumb) from pointer seeding or gap filling, kept only if they explore cleanly.
    untrusted: Vec<(u32, bool)>,
    /// Untrusted entries that are direct call targets of accepted code (vs. speculative seeds).
    called: BTreeSet<u32>,
    /// Every decoded address and its mode, across all accepted functions.
    decoded_mode: HashMap<u32, bool>,
    /// Untrusted entries explored and dropped because they didn't decode cleanly.
    rejected: BTreeSet<u32>,
    rejected_thumb: usize,
    /// Seed candidates that failed the cheap plausibility check. Unlike `rejected`, a real
    /// call to one of these (e.g. a resolved `blx rN`) still gets it explored.
    implausible: BTreeSet<u32>,
    /// Functions known not to return: code after calls to them isn't followed.
    noreturn: &'a HashSet<u32>,
    trusted_count: usize,
    /// Functions of static-initializer tables: added last (`add_initializers`).
    initializers: BTreeSet<(u32, bool)>,
}

/// The result of exploring one function, committed only if the function is accepted.
struct Exploration {
    f: Function,
    callees: Vec<(u32, bool)>,
    /// possible stubs after calls to `pops_caller` helpers; always explored as untrusted
    stubs: Vec<(u32, bool)>,
    pops_caller: Vec<u32>,
    issues: Vec<Issue>,
    data_words: Vec<u32>,
    pc_relative: Vec<u32>,
    /// functions of a static-initializer table (`initializer_table`)
    initializers: Vec<(u32, bool)>,
}

// Only simple data processing, loads/stores and multiplies are needed for this proof. Anything
// whose flag effects are uncertain stops the backwards walk (in particular calls and coprocessor
// transfers). Flow::Next also excludes writes to PC.
fn preserves_nzcv(insn: &Insn) -> bool {
    matches!(flow(insn), Flow::Next)
        && match insn.op {
            Op::DataProc { op, s: false, .. } => !op.is_test(),
            Op::Mem { .. } | Op::Mul { s: false, .. } | Op::MulLong { s: false, .. }
            | Op::Multi { psr: false, .. } | Op::Clz { .. } | Op::Extend { .. } | Op::Rev { .. }
            | Op::Pkh { .. } | Op::VMem { .. } | Op::VMulti { .. } => true,
            _ => false,
        }
}

fn opposite(a: Cond, b: Cond) -> bool {
    use Cond::*;
    matches!((a, b), (Eq, Ne) | (Ne, Eq) | (Cs, Cc) | (Cc, Cs) | (Mi, Pl) | (Pl, Mi)
        | (Vs, Vc) | (Vc, Vs) | (Hi, Ls) | (Ls, Hi) | (Ge, Lt) | (Lt, Ge)
        | (Gt, Le) | (Le, Gt))
}

/// The conservative first walk already found every modeled entry into the straight-line block.
/// If no jump/call/return target enters it other than the first branch's fall-through, and NZCV
/// is preserved all the way to the opposite branch, that second branch cannot fall through.
/// Restrict this retry to undecodable words independently identified as literals; never turn an
/// arbitrary unknown extent of speculative code into a function.
///
/// The first of the two branches may also be a conditional call to a function known not to return
/// (`bleq abort; popne {.., lr}; bne next`): past it, its condition is false just the same. And the
/// first words of the literal pool may happen to decode, so the undecodable one can come later: every
/// word from the branch to it must then be a literal too.
fn complementary_fallthroughs(e: &Exploration, noreturn: &HashSet<u32>) -> BTreeSet<u32> {
    let mut blocked = BTreeSet::new();
    if e.f.thumb || e.issues.iter().any(|i| i.kind == IssueKind::IndirectJump)
        || !e.issues.iter().any(|i| i.kind == IssueKind::Undecodable && e.data_words.contains(&i.addr)) {
        return blocked;
    }
    let mut targets = BTreeSet::from([e.f.entry]);
    for insn in e.f.insns.values() {
        match flow(insn) {
            Flow::Jump { target, .. } | Flow::Call { target, .. } => { targets.insert(target); }
            _ => {}
        }
    }
    targets.extend(e.f.manual_calls.values().copied());
    for resolved in e.f.resolved.values() {
        if let Resolved::Target(t) = resolved { targets.insert(*t & !1); }
    }
    for (_, table) in &e.f.jump_tables { targets.extend(table.iter().copied()); }
    for issue in &e.issues {
        if issue.kind != IssueKind::Undecodable || !e.data_words.contains(&issue.addr) { continue; }
        let Some(mut site) = issue.addr.checked_sub(4) else { continue; };
        while e.data_words.contains(&site) && e.f.insns.contains_key(&site) {
            let Some(before) = site.checked_sub(4) else { break; };
            site = before;
        }
        let Some(last) = e.f.insns.get(&site) else { continue; };
        if !matches!(flow(last), Flow::Jump { also_next: true, .. })
            || targets.range(site + 4..=issue.addr).next().is_some() { continue; }
        let mut at = site;
        while let Some(prev) = at.checked_sub(4) {
            let Some(first) = e.f.insns.get(&prev) else { break; };
            let leaves = match flow(first) {
                Flow::Jump { also_next, .. } => also_next,
                Flow::Call { target, .. } => first.cond != Cond::Al && noreturn.contains(&target),
                _ => false,
            };
            if leaves {
                // Any independent edge into this block would invalidate the condition proof.
                if opposite(first.cond, last.cond) && targets.range(at..=site).next().is_none() {
                    blocked.insert(site);
                }
                break;
            }
            if targets.contains(&at) || !preserves_nzcv(first) { break; }
            at = prev;
        }
    }
    blocked
}

impl<'a> Discoverer<'a> {
    pub fn new(image: &'a Image, noreturn: &'a HashSet<u32>) -> Self {
        Discoverer {
            image,
            analysis: Analysis {
                functions: BTreeMap::new(),
                issues: Vec::new(),
                rejections: Vec::new(),
                data_words: BTreeSet::new(),
                pc_relative: BTreeSet::new(),
                pops_caller: BTreeSet::new(),
            },
            trusted: Vec::new(),
            untrusted: Vec::new(),
            called: BTreeSet::new(),
            decoded_mode: HashMap::new(),
            rejected: BTreeSet::new(),
            rejected_thumb: 0,
            implausible: BTreeSet::new(),
            noreturn,
            trusted_count: 0,
            initializers: BTreeSet::new(),
        }
    }

    pub fn add_entry(&mut self, addr: u32, thumb: bool) {
        self.trusted.push((addr, thumb));
    }

    /// Queues entry points known from outside the code (bit 0 set for Thumb) as candidates: a
    /// module's exports can be data (its control object), so each must look like code.
    pub fn add_candidates(&mut self, seeds: &[u32]) {
        for &v in seeds {
            let (addr, thumb) = (v & !1, v & 1 != 0);
            if !self.image.in_text(addr) || (!thumb && addr % 4 != 0) || self.analysis.functions.contains_key(&addr) {
                continue;
            }
            if self.plausible_entry(addr, thumb, true) {
                self.untrusted.push((addr, thumb));
            }
        }
    }

    /// Queues the functions of static-initializer tables that nothing else found; whether there
    /// were any. Last, so that a game whose table was found as pointers is discovered as before.
    pub fn add_initializers(&mut self) -> bool {
        let missing: Vec<_> =
            self.initializers.iter().copied().filter(|(a, _)| !self.analysis.functions.contains_key(a)).collect();
        for &(addr, thumb) in &missing {
            self.rejected.remove(&key(addr, thumb)); // known to be called
        }
        self.trusted.extend(&missing);
        !missing.is_empty()
    }

    /// Functions reached from trusted entries (the entry point and its direct calls).
    pub fn trusted_count(&self) -> usize {
        self.trusted_count
    }

    /// (ARM, Thumb) candidate entries rejected so far, by either check.
    pub fn rejected_counts(&self) -> (usize, usize) {
        let thumb = self.rejected_thumb;
        (self.rejected.len() + self.implausible.len() - thumb, thumb)
    }

    #[cfg(test)]
    pub fn run(&mut self) {
        self.run_with(&mut || Ok(())).expect("non-cancellable discovery");
    }

    fn run_with(&mut self, checkpoint: &mut dyn FnMut() -> Result<(), String>) -> Result<(), String> {
        let mut visited = 0usize;
        loop {
            if visited & 127 == 0 { checkpoint()?; }
            visited += 1;
            let (entry, thumb, trusted) = match self.trusted.pop() {
                Some((a, t)) => (a, t, true),
                None => match self.untrusted.pop() {
                    Some((a, t)) => (a, t, false),
                    None => break,
                },
            };
            if self.analysis.functions.contains_key(&entry) || self.rejected.contains(&key(entry, thumb)) {
                continue;
            }
            // A candidate on an instruction boundary of code already decoded in the same mode is
            // a likely entry point (e.g. a virtual function a tail jump got absorbed into), so it
            // becomes its own function; shared code is just emitted twice. Code decoded in the
            // other mode can't be a function start.
            if !trusted && !self.called.contains(&key(entry, thumb)) && self.decoded_mode.get(&entry) == Some(&!thumb) {
                continue;
            }
            let mut e = self.explore(entry, thumb);
            let mut clean = e.issues.iter().all(|i| i.kind == IssueKind::IndirectJump);
            if !trusted && !clean {
                // A compiler can end an ARM routine with complementary branches, separated by
                // predicated instructions which preserve NZCV. The impossible fall-through may
                // enter its literal pool. Retry only when the first walk proves this pattern.
                let blocked = complementary_fallthroughs(&e, self.noreturn);
                if !blocked.is_empty() {
                    let retry = self.explore_pruned(entry, thumb, &blocked);
                    if retry.issues.iter().all(|i| i.kind == IssueKind::IndirectJump) {
                        e = retry;
                        clean = true;
                    }
                }
            }
            if !trusted && !clean {
                if let Some(first) = e.issues.iter().find(|i| i.kind != IssueKind::IndirectJump) {
                    self.analysis.rejections.push(Rejection {
                        entry,
                        thumb,
                        kind: first.kind,
                        at: first.addr,
                    });
                }
                self.reject(entry, thumb);
                continue;
            }
            for &addr in e.f.insns.keys() {
                self.decoded_mode.insert(addr, thumb);
            }
            if !trusted {
                self.called.extend(e.callees.iter().map(|&(a, t)| key(a, t)));
            }
            if trusted {
                &mut self.trusted
            } else {
                &mut self.untrusted
            }
            .extend(e.callees);
            self.untrusted.extend(e.stubs);
            self.analysis.pops_caller.extend(e.pops_caller);
            self.analysis.issues.extend(e.issues);
            self.analysis.data_words.extend(e.data_words);
            self.analysis.pc_relative.extend(e.pc_relative);
            self.initializers.extend(e.initializers);
            let end = e.f.insns.values().next_back().map(|i| i.addr + i.size as u32);
            self.analysis.functions.insert(entry, e.f);
            self.trusted_count += trusted as usize;
            if let Some(end) = end {
                self.queue_following(end, thumb);
            }
        }
        Ok(())
    }

    /// Gap filling, chained: after a function ends, try the next unclaimed address (past any
    /// literal pool) as a provisional function. Thumb ones must start with `push {.., lr}`:
    /// ARM code and data read as Thumb decode too easily for the general check alone.
    fn queue_following(&mut self, end: u32, thumb: bool) {
        let mut next = if thumb { end } else { end.next_multiple_of(4) };
        if thumb && self.analysis.data_words.contains(&(next.next_multiple_of(4))) {
            next = next.next_multiple_of(4);
        }
        while self.analysis.data_words.contains(&next) {
            next += 4;
        }
        if thumb && !is_thumb_push_lr(self.image.u16(next)) {
            return;
        }
        if self.image.in_text(next)
            && !self.decoded_mode.contains_key(&next)
            && !self.rejected.contains(&key(next, thumb))
            && !self.implausible.contains(&key(next, thumb))
            && !self.analysis.functions.contains_key(&next)
            && self.plausible_entry(next, thumb, false)
        {
            self.untrusted.push((next, thumb));
        }
    }

    pub fn finish(mut self) -> Analysis {
        self.analysis.issues.sort_by_key(|i| (i.kind, i.addr));
        self.analysis.issues.dedup_by_key(|i| (i.kind, i.addr));
        self.analysis
    }

    fn reject(&mut self, addr: u32, thumb: bool) {
        if self.rejected.insert(key(addr, thumb)) && thumb {
            self.rejected_thumb += 1;
        }
    }

    fn decode(&self, addr: u32, thumb: bool) -> Option<Insn> {
        if thumb {
            thumb::decode(addr, self.image.u16(addr)?, self.image.u16(addr + 2))
        } else {
            arm::decode(addr, self.image.u32(addr)?)
        }
    }

    fn explore(&self, entry: u32, thumb: bool) -> Exploration {
        self.explore_pruned(entry, thumb, &BTreeSet::new())
    }

    fn explore_pruned(&self, entry: u32, thumb: bool, no_fallthrough: &BTreeSet<u32>) -> Exploration {
        let mut e = Exploration {
            f: Function {
                entry,
                thumb,
                insns: BTreeMap::new(),
                jump_tables: Vec::new(),
                exits: false,
                tail_calls: Vec::new(),
                resolved: BTreeMap::new(),
                manual_calls: BTreeMap::new(),
            },
            callees: Vec::new(),
            stubs: Vec::new(),
            pops_caller: Vec::new(),
            issues: Vec::new(),
            data_words: Vec::new(),
            pc_relative: Vec::new(),
            initializers: Vec::new(),
        };
        let issue = |e: &mut Exploration, kind, addr| {
            e.issues.push(Issue {
                kind,
                addr,
                function: entry,
            })
        };
        let mut pending = vec![entry];
        let mut indirect: Vec<u32> = Vec::new();

        loop {
            while let Some(addr) = pending.pop() {
                if e.f.insns.contains_key(&addr) {
                    continue;
                }
                if !self.image.in_text(addr) {
                    issue(&mut e, IssueKind::TargetOutsideText, addr);
                    continue;
                }
                // stop at another function's entry: we fell or jumped into it, i.e. a tail call
                if addr != entry && self.analysis.functions.contains_key(&addr) {
                    e.f.tail_calls.push(addr);
                    continue;
                }
                if self.decoded_mode.get(&addr).is_some_and(|&mode| mode != thumb) {
                    issue(&mut e, IssueKind::ModeConflict, addr);
                    continue;
                }
                let Some(insn) = self.decode(addr, thumb) else {
                    issue(&mut e, IssueKind::Undecodable, addr);
                    continue;
                };
                e.f.insns.insert(addr, insn);
                self.literal_words(&insn, &mut e.data_words);
                if let Some(v) = self.pc_relative_value(&insn) {
                    e.pc_relative.push(v);
                }
                let next = addr + insn.size as u32;
                let call = |e: &mut Exploration, target: u32, thumb: bool| {
                    if self.image.in_text(target) {
                        e.callees.push((target, thumb));
                    } else {
                        issue(e, IssueKind::TargetOutsideText, target);
                    }
                };

                match flow(&insn) {
                    Flow::Next => pending.push(next),
                    Flow::IndirectCall => {
                        indirect.push(addr);
                        pending.push(next);
                    }
                    Flow::Call {
                        target,
                        thumb: callee_thumb,
                    } => {
                        call(&mut e, target, callee_thumb);
                        let pops = pops_caller(self.image, target, callee_thumb);
                        if pops {
                            e.pops_caller.push(target);
                            for k in 0..POPS_CALLER_STUBS {
                                e.stubs.push((next + 4 + 4 * k, thumb));
                            }
                        }
                        // a conditional call to a noreturn function (`blne abort`) may be skipped
                        if insn.cond != Cond::Al || !(pops || self.noreturn.contains(&target)) {
                            pending.push(next);
                        }
                    }
                    Flow::Jump { target, also_next } => {
                        if also_next && !no_fallthrough.contains(&addr) {
                            pending.push(next);
                        }
                        // hand-written assembly: `add lr, pc, #n; b target` is a call that
                        // resumes just after the branch
                        if let Some(Value::Const(r)) = self.resolve(&e.f, addr, LR, 0)
                            && (r & 1 != 0) == thumb
                            && (r & !1) > addr
                            && (r & !1) - addr <= 64
                        {
                            let ret = r & !1;
                            call(&mut e, target, thumb);
                            e.f.manual_calls.insert(addr, ret);
                            pending.push(ret);
                            continue;
                        }
                        if self.analysis.functions.contains_key(&target) && target != entry {
                            e.f.tail_calls.push(target);
                            continue;
                        }
                        pending.push(target);
                    }
                    Flow::Return { also_next } => {
                        e.f.exits = true;
                        if also_next {
                            pending.push(next);
                        }
                    }
                    Flow::IndirectJump { also_next } => {
                        indirect.push(addr);
                        if also_next {
                            pending.push(next);
                        }
                    }
                    Flow::Stop => {}
                }
            }

            // Resolve register calls/jumps now that the function's code is known: during the
            // depth-first walk, the instructions that set a register may not have been decoded
            // yet. A jump table found here adds code, so walk again until nothing changes.
            indirect.sort_unstable();
            indirect.dedup();
            let mut unresolved = Vec::new();
            for site in std::mem::take(&mut indirect) {
                let insn = e.f.insns[&site];
                let resolved = match insn.op {
                    Op::BranchReg { rm, .. } => self.resolve(&e.f, site, rm, 0),
                    // `mov pc, rN`
                    Op::DataProc { op: DpOp::Mov, rd: PC, op2: Operand2::Reg(sh), .. }
                        if sh.kind == ShiftKind::Lsl && sh.amount == ShiftAmount::Imm(0) =>
                    {
                        self.resolve(&e.f, site, sh.rm, 0)
                    }
                    // long-branch veneer: `ldr pc, =target`
                    Op::Mem {
                        load: true,
                        size: MemSize::Word,
                        addr: MemAddr::Abs(lit),
                        ..
                    } => self.image.value(lit).map(Value::Const),
                    _ => None,
                };
                let is_call = matches!(flow(&insn), Flow::IndirectCall);
                match resolved {
                    Some(Value::Const(t)) if self.image.in_text(t & !1) => {
                        e.callees.push((t & !1, t & 1 != 0));
                        e.f.resolved.insert(site, Resolved::Target(t));
                        if !is_call {
                            e.f.tail_calls.push(t & !1);
                        }
                    }
                    Some(Value::Const(t)) if !is_call => {
                        issue(&mut e, IssueKind::TargetOutsideText, t);
                    }
                    Some(Value::Popped) if !is_call => {
                        e.f.exits = true;
                        e.f.resolved.insert(site, Resolved::Return);
                    }
                    _ if is_call => {}
                    _ => match self.jump_table(&e.f, &insn, &mut e.data_words) {
                        Some(targets) => {
                            pending.extend(targets.iter().copied());
                            e.f.jump_tables.push((site, targets));
                        }
                        None => {
                            // hand-written assembly: targets from a table of offsets relative to a
                            // PC-derived base, and calls with a hand-set return address
                            let table = self.relative_table_targets(&e.f, &insn);
                            if let Some(targets) = &table {
                                e.callees.extend(targets.iter().map(|&t| (t, insn.thumb)));
                                e.f.tail_calls.extend(targets.iter().copied());
                            }
                            // each function a static-initializer loop calls
                            e.initializers.extend(self.initializer_table(&insn).unwrap_or_default());
                            let ret = match self.resolve(&e.f, site, LR, 0) {
                                Some(Value::Const(r)) if self.image.in_text(r & !1) && (r & 1 != 0) == insn.thumb => {
                                    Some(r & !1)
                                }
                                _ => None,
                            };
                            if let Some(r) = ret {
                                e.f.manual_calls.insert(site, r);
                                pending.push(r);
                            }
                            if table.is_none() && ret.is_none() {
                                unresolved.push(site);
                            }
                        }
                    },
                }
            }
            if pending.is_empty() {
                for site in unresolved {
                    issue(&mut e, IssueKind::IndirectJump, site);
                    e.f.exits = true;
                }
                break;
            }
            // new code from jump tables may also make these resolvable
            indirect = unresolved;
        }

        // addresses built from PC in registers (`ldr r1, =offset; add r1, pc`): possible
        // function pointers stored for later, e.g. callbacks
        for insn in e.f.insns.values() {
            let Op::DataProc { op: DpOp::Add, rd, rn, op2: Operand2::Reg(sh), .. } = insn.op else { continue };
            if rd == PC || (rn != PC && sh.rm != PC) {
                continue;
            }
            let after = insn.addr + insn.size as u32;
            if let Some(Value::Const(v)) = self.resolve(&e.f, after, rd, 0)
                && self.image.in_text(v & !1)
            {
                e.pc_relative.push(v);
            }
        }
        e
    }

    /// What `reg` holds just before `at`, found by walking back through straight-line code.
    fn resolve(&self, f: &Function, at: u32, reg: Reg, depth: u32) -> Option<Value> {
        if depth > 8 {
            return None;
        }
        let mut expect = at;
        for (&addr, insn) in f.insns.range(..at).rev().take(24) {
            if addr + insn.size as u32 != expect {
                return None; // gap: not straight-line code
            }
            // an unconditional branch/return before us means we're only reached by a jump
            let falls_through = match flow(insn) {
                Flow::Jump { also_next, .. } | Flow::Return { also_next } | Flow::IndirectJump { also_next } => {
                    also_next
                }
                Flow::Stop => false,
                _ => true,
            };
            if !falls_through {
                return None;
            }
            expect = addr;
            if insn.writes() & (1 << reg) == 0 {
                continue;
            }
            if insn.cond != Cond::Al {
                return None;
            }
            let read = |r: Reg| -> Option<u32> {
                if r == PC {
                    Some(insn.pc_value())
                } else {
                    match self.resolve(f, addr, r, depth + 1)? {
                        Value::Const(v) => Some(v),
                        Value::Popped => None,
                    }
                }
            };
            let plain = |op2: &Operand2| match op2 {
                Operand2::Reg(s) if s.kind == ShiftKind::Lsl && s.amount == ShiftAmount::Imm(0) => Some(s.rm),
                _ => None,
            };
            return match &insn.op {
                Op::DataProc {
                    op: DpOp::Mov,
                    op2: Operand2::Imm { value, .. },
                    ..
                } => Some(Value::Const(*value)),
                // a copy passes the value through, including "the return address"
                Op::DataProc { op: DpOp::Mov, op2, .. } => match plain(op2)? {
                    PC => Some(Value::Const(insn.pc_value())),
                    rm => self.resolve(f, addr, rm, depth + 1),
                },
                Op::DataProc {
                    op: op @ (DpOp::Add | DpOp::Sub),
                    rn,
                    op2,
                    ..
                } => {
                    let lhs = read(*rn)?;
                    let rhs = match op2 {
                        Operand2::Imm { value, .. } => *value,
                        _ => read(plain(op2)?)?,
                    };
                    Some(Value::Const(if *op == DpOp::Add {
                        lhs.wrapping_add(rhs)
                    } else {
                        lhs.wrapping_sub(rhs)
                    }))
                }
                Op::Mem {
                    load: true,
                    size: MemSize::Word,
                    rt,
                    addr: MemAddr::Abs(a),
                    ..
                } if *rt == reg => Some(Value::Const(self.image.value(*a)?)),
                Op::Multi {
                    load: true,
                    rn: SP,
                    regs,
                    ..
                } if regs & (1 << reg) != 0 => Some(Value::Popped),
                Op::Mem {
                    load: true,
                    rt,
                    addr:
                        MemAddr::Base {
                            rn: SP,
                            add: true,
                            pre_index: false,
                            ..
                        },
                    ..
                } if *rt == reg => Some(Value::Popped),
                _ => None,
            };
        }
        // LR untouched since the function was entered: it's still the return address
        if reg == LR && expect == f.entry {
            return Some(Value::Popped);
        }
        None
    }

    /// Queues likely function pointers of one mode found in .rodata, .data, literal pools
    /// and unclaimed parts of .text. Returns how many new entries were queued.
    pub fn seed_pointers(&mut self, want_thumb: bool) -> usize {
        let img = self.image;
        let mut candidates: Vec<u32> = Vec::new();
        for seg in [&img.rodata, &img.data] {
            candidates.extend((seg.addr..seg.addr + seg.size).step_by(4).filter_map(|a| img.u32(a)));
        }
        candidates.extend(self.analysis.data_words.iter().filter_map(|&a| img.u32(a)));
        // data embedded in .text that no code has claimed (e.g. static-initializer tables)
        candidates.extend(
            (img.text.addr..img.text.addr + img.text.size)
                .step_by(4)
                .filter(|a| !self.decoded_mode.contains_key(a) && !self.decoded_mode.contains_key(&(a + 2)))
                .filter_map(|a| img.u32(a)),
        );
        candidates.extend(self.relative_pointer_runs());
        candidates.extend(self.analysis.pc_relative.iter().copied());
        if want_thumb {
            // uncovered Thumb `push {.., lr}` prologues that aren't inside known ARM code
            candidates.extend(
                (img.text.addr..img.text.addr + img.text.size)
                    .step_by(2)
                    .filter(|&a| is_thumb_push_lr(img.u16(a)))
                    .filter(|a| {
                        !self.decoded_mode.contains_key(a)
                            && !self.analysis.data_words.contains(&(a & !3))
                            && self.decoded_mode.get(&(a & !3)) != Some(&false)
                    })
                    .map(|a| a | 1),
            );
        } else {
            // gap filling: unclaimed ARM-aligned bytes right after ARM code or a literal
            // pool we already know about; and uncovered `push {.., lr}` prologues
            candidates.extend(
                (img.text.addr + 4..img.text.addr + img.text.size)
                    .step_by(4)
                    .filter(|a| !self.decoded_mode.contains_key(a) && !self.analysis.data_words.contains(a))
                    .filter(|&a| {
                        self.decoded_mode.get(&(a - 4)) == Some(&false)
                            || self.analysis.data_words.contains(&(a - 4))
                            || is_push_lr(img.u32(a).and_then(|w| arm::decode(a, w)))
                    }),
            );
        }
        candidates.sort_unstable();
        candidates.dedup();
        let tables = self.pointer_table_entries();

        let mut added = 0;
        for v in candidates {
            let (addr, thumb) = (v & !1, v & 1 != 0);
            if thumb != want_thumb || !img.in_text(addr) || (!thumb && addr % 4 != 0) {
                continue;
            }
            if self.analysis.functions.contains_key(&addr)
                || self.decoded_mode.get(&addr) == Some(&!thumb)
                || self.rejected.contains(&key(addr, thumb))
                || self.implausible.contains(&key(addr, thumb))
            {
                continue;
            }
            if self.plausible_entry(addr, thumb, tables.contains(&v)) {
                self.untrusted.push((addr, thumb));
                added += 1;
            } else {
                self.implausible.insert(key(addr, thumb));
                if thumb {
                    self.rejected_thumb += 1;
                }
            }
        }
        added
    }

    /// Values in runs of 3+ consecutive words in .rodata/.data that all point into .text, like
    /// vtables and callback tables. Being in such a run is strong evidence on its own.
    fn pointer_table_entries(&self) -> HashSet<u32> {
        let img = self.image;
        let mut out = HashSet::new();
        for seg in [&img.rodata, &img.data] {
            let mut run = Vec::new();
            for a in (seg.addr..seg.addr + seg.size + 4).step_by(4) {
                match img.u32(a).filter(|&w| a < seg.addr + seg.size && img.in_text(w & !1)) {
                    Some(w) => run.push(w),
                    None => {
                        if run.len() >= 3 {
                            out.extend(run.iter().copied());
                        }
                        run.clear();
                    }
                }
            }
        }
        out
    }

    /// Targets of self-relative pointer tables (each word is an offset from its own address,
    /// as in armcc's static-initializer table). Only runs of 8+ consecutive words that all
    /// land in .text count, which random data essentially never produces.
    fn relative_pointer_runs(&self) -> Vec<u32> {
        let img = self.image;
        let mut out = Vec::new();
        for seg in [&img.rodata, &img.data] {
            let mut run = Vec::new();
            for a in (seg.addr..seg.addr + seg.size).step_by(4) {
                let target = img.u32(a).map(|w| a.wrapping_add(w));
                match target {
                    Some(t) if img.in_text(t & !1) => run.push(t),
                    _ => {
                        if run.len() >= 8 {
                            out.append(&mut run);
                        }
                        run.clear();
                    }
                }
            }
            if run.len() >= 8 {
                out.append(&mut run);
            }
        }
        out
    }

    /// A pointer target looks like code if it decodes cleanly up to its first block end
    /// without running into code already decoded in the other mode.
    ///
    /// ARM data decodes as *something* most of the time, so ARM candidates must also start
    /// unconditionally and be at least half unconditional. Short compiled functions with
    /// conditional moves can be ~70% AL; random words are AL only ~1 time in 15. `in_table`
    /// (the pointer came from a vtable-like run) skips the ratio: tiny predicated accessors
    /// are common there.
    fn plausible_entry(&self, start: u32, thumb: bool, in_table: bool) -> bool {
        let mut addr = start;
        let (mut total, mut unconditional) = (0, 0);
        let ok = |total: u32, unconditional: u32| thumb || in_table || unconditional * 2 >= total;
        for _ in 0..48 {
            if let Some(&mode) = self.decoded_mode.get(&addr) {
                return mode == thumb && ok(total, unconditional);
            }
            let Some(insn) = self.decode(addr, thumb) else {
                return false;
            };
            if addr == start && insn.cond != Cond::Al {
                return false;
            }
            total += 1;
            unconditional += (insn.cond == Cond::Al) as u32;
            match flow(&insn) {
                Flow::Next | Flow::Call { .. } | Flow::IndirectCall => {}
                Flow::Jump { also_next: true, .. } | Flow::Return { also_next: true } => {}
                Flow::IndirectJump { also_next: true } => {}
                Flow::Stop => return false,
                _ => return ok(total, unconditional),
            }
            addr += insn.size as u32;
        }
        ok(total, unconditional)
    }

    /// An address in .text computed from PC: ARM `add/sub rX, pc, #imm`, or Thumb ADR
    /// (decoded as a `mov` of the resolved address; Thumb MOV immediates are 8-bit).
    fn pc_relative_value(&self, insn: &Insn) -> Option<u32> {
        let v = match insn.op {
            Op::DataProc {
                op: DpOp::Add,
                rn: PC,
                op2: Operand2::Imm { value, .. },
                ..
            } => insn.pc_value().wrapping_add(value),
            Op::DataProc {
                op: DpOp::Sub,
                rn: PC,
                op2: Operand2::Imm { value, .. },
                ..
            } => insn.pc_value().wrapping_sub(value),
            Op::DataProc {
                op: DpOp::Mov,
                s: false,
                op2: Operand2::Imm { value, .. },
                ..
            } if insn.thumb => value,
            _ => return None,
        };
        self.image.in_text(v & !1).then_some(v)
    }

    /// Records PC-relative literal loads in .text so coverage counts literal pools.
    fn literal_words(&self, insn: &Insn, out: &mut Vec<u32>) {
        let (addr, words) = match insn.op {
            Op::Mem {
                addr: MemAddr::Abs(a),
                size,
                ..
            } => (a, if size == MemSize::Dual { 2 } else { 1 }),
            Op::VMem {
                addr: MemAddr::Abs(a),
                d,
                ..
            } => (a, if matches!(d, FReg::D(_)) { 2 } else { 1 }),
            _ => return,
        };
        for i in 0..words {
            let a = addr + i * 4;
            if self.image.in_text(a) {
                out.push(a & !3);
            }
        }
    }

    /// `add pc, rA, rB` where one register is a constant base (from PC) and the other was loaded
    /// from `[base, rI(, lsl #2)]`: a table of offsets relative to the base. The length isn't
    /// bounded in the code, so entries are read while they give nearby, decodable code.
    fn relative_table_targets(&self, f: &Function, insn: &Insn) -> Option<Vec<u32>> {
        let Op::DataProc { op: DpOp::Add, rd: PC, rn, op2: Operand2::Reg(sh), .. } = insn.op else {
            return None;
        };
        if sh.kind != ShiftKind::Lsl || sh.amount != ShiftAmount::Imm(0) || insn.cond != Cond::Al || insn.thumb {
            return None;
        }
        let constant = |r: Reg| match self.resolve(f, insn.addr, r, 0) {
            Some(Value::Const(v)) => Some(v),
            _ => None,
        };
        let (base, loaded) = match (constant(rn), constant(sh.rm)) {
            (Some(b), None) => (b, sh.rm),
            (None, Some(b)) => (b, rn),
            _ => return None,
        };
        // the offset register must come from a load indexed off the same base
        let load = f.insns.range(..insn.addr).rev().take(8).map(|(_, i)| i).find(|i| i.writes() & (1 << loaded) != 0)?;
        let Op::Mem { load: true, size: MemSize::Word, addr: MemAddr::Base { rn: lb, offset: MemOffset::Reg(_), add: true, pre_index: true, writeback: false }, .. } = load.op else {
            return None;
        };
        if constant(lb).is_none_or(|v| v != base) && self.resolve(f, load.addr, lb, 0).is_none_or(|v| !matches!(v, Value::Const(c) if c == base)) {
            return None;
        }
        let mut targets = Vec::new();
        for i in 0..256u32 {
            let Some(off) = self.image.u32(base + i * 4) else { break };
            let t = base.wrapping_add(off);
            let near = t.abs_diff(base) < 0x10000;
            if !near || t % 4 != 0 || !self.image.in_text(t) || self.decode(t, false).is_none() {
                break;
            }
            targets.push(t);
        }
        (!targets.is_empty()).then_some(targets)
    }

    /// The functions called by armcc's static-initializer loop, which `insn` (its `mov pc`) belongs
    /// to. Its table holds offsets, each from its own address:
    ///   loop: `ldr rV, [rP]` / `add lr, pc, #4` / `add rV, rV, rP` / `mov pc, rV`
    ///         `add rP, rP, #4` / `cmp rP, rE` / `bne loop`
    /// The bounds rP and rE are set by the code just before the loop, which may enter it at `cmp`.
    /// That code is read from the image, as the loop may also be explored from its middle, as a
    /// function of its own.
    fn initializer_table(&self, insn: &Insn) -> Option<Vec<(u32, bool)>> {
        let plain = |op2: &Operand2| match op2 {
            Operand2::Reg(s) if s.kind == ShiftKind::Lsl && s.amount == ShiftAmount::Imm(0) => Some(s.rm),
            _ => None,
        };
        let at = |addr: u32| self.decode(addr, false).filter(|i| i.cond == Cond::Al);
        if insn.thumb || insn.cond != Cond::Al {
            return None;
        }
        let Op::DataProc { op: DpOp::Mov, rd: PC, op2, .. } = &insn.op else { return None };
        let value = plain(op2)?;
        let head = insn.addr.checked_sub(12)?;
        // the offset is added to the address it was read from
        let Op::DataProc { op: DpOp::Add, rd, rn, op2, .. } = &at(insn.addr - 4)?.op else { return None };
        let rm = plain(op2)?;
        let pointer = if *rn == value { rm } else { *rn };
        if *rd != value || (*rn != value && rm != value) || pointer == value {
            return None;
        }
        let Op::Mem { load: true, size: MemSize::Word, rt, addr: MemAddr::Base { rn, writeback: false, .. }, .. } = &at(head)?.op else {
            return None;
        };
        if *rt != value || *rn != pointer {
            return None;
        }
        // on to the next word, until the end
        let Op::DataProc { op: DpOp::Add, rd, rn, op2: Operand2::Imm { value: 4, .. }, .. } = &at(insn.addr + 4)?.op else { return None };
        if *rd != pointer || *rn != pointer {
            return None;
        }
        let Op::DataProc { op: DpOp::Cmp, rn, op2, .. } = &at(insn.addr + 8)?.op else { return None };
        let limit = plain(op2)?;
        if *rn != pointer {
            return None;
        }
        let Flow::Jump { target, also_next: true } = flow(&self.decode(insn.addr + 12, false)?) else { return None };
        if target != head {
            return None;
        }
        let mut before = Function {
            entry: 0,
            thumb: false,
            insns: BTreeMap::new(),
            jump_tables: Vec::new(),
            exits: false,
            tail_calls: Vec::new(),
            resolved: BTreeMap::new(),
            manual_calls: BTreeMap::new(),
        };
        for k in 1..=24 {
            let Some(i) = head.checked_sub(4 * k).and_then(|a| self.decode(a, false)) else { break };
            before.insns.insert(i.addr, i);
        }
        // entered by its test: `b` to the `cmp`, just before the loop
        let set = match before.insns.get(&(head - 4)).map(flow) {
            Some(Flow::Jump { target, also_next: false }) if target == insn.addr + 8 => head - 4,
            _ => head,
        };
        let bound = |reg: Reg| match self.resolve(&before, set, reg, 0) {
            Some(Value::Const(v)) => Some(v),
            _ => None,
        };
        let (start, end) = (bound(pointer)?, bound(limit)?);
        if start % 4 != 0 || end % 4 != 0 || start >= end || end - start > 0x40000 {
            return None;
        }
        let mut targets = Vec::new();
        for a in (start..end).step_by(4) {
            let t = a.wrapping_add(self.image.u32(a)?);
            if self.image.in_text(t & !1) && (t & 1 != 0 || t % 4 == 0) {
                targets.push((t & !1, t & 1 != 0));
            }
        }
        Some(targets)
    }

    /// Recognizes ARM switch idioms guarded by `cmp rX, #N` with condition LS (or LO):
    ///   `addls pc, pc, rX, lsl #2`  followed by N+1 `b` instructions
    ///   `ldrls pc, [pc, rX, lsl #2]` followed by N+1 address words
    /// (the instruction after the jump is the default case, reached by fallthrough).
    fn jump_table(&self, f: &Function, insn: &Insn, data: &mut Vec<u32>) -> Option<Vec<u32>> {
        // LS after `cmp rX, #N` allows 0..=N; LO allows 0..N
        let inclusive = match insn.cond {
            Cond::Ls => true,
            Cond::Cc => false,
            _ => return None,
        };
        if insn.thumb {
            return None;
        }
        let index = match insn.op {
            Op::DataProc {
                op: DpOp::Add,
                rn: PC,
                op2:
                    Operand2::Reg(Shifted {
                        rm,
                        kind: ShiftKind::Lsl,
                        amount: ShiftAmount::Imm(2),
                    }),
                ..
            } => rm,
            Op::Mem {
                load: true,
                size: MemSize::Word,
                addr:
                    MemAddr::Base {
                        rn: PC,
                        offset:
                            MemOffset::Reg(Shifted {
                                rm,
                                kind: ShiftKind::Lsl,
                                amount: ShiftAmount::Imm(2),
                            }),
                        add: true,
                        pre_index: true,
                        writeback: false,
                    },
                ..
            } => rm,
            _ => return None,
        };
        let is_add = matches!(insn.op, Op::DataProc { .. });

        // the bounding `cmp index, #N` is the last flag-setting instruction before the jump;
        // the compiler may schedule unrelated loads/stores in between
        let mut max = None;
        for (_, prev) in f.insns.range(..insn.addr).rev().take(16) {
            if prev.writes() & (1 << index) != 0 || !matches!(flow(prev), Flow::Next) {
                break;
            }
            match prev.op {
                Op::DataProc {
                    op: DpOp::Cmp,
                    rn,
                    op2: Operand2::Imm { value, .. },
                    ..
                } if rn == index && prev.cond == Cond::Al => {
                    max = Some(value);
                    break;
                }
                Op::DataProc { op, s, .. } if s || op.is_test() => break,
                Op::Mul { .. } | Op::Mrs { .. } | Op::Msr { .. } => break,
                _ => {}
            }
        }
        let max = max?;
        if max > 4096 || (!inclusive && max == 0) {
            return None;
        }
        let count = if inclusive { max + 1 } else { max };

        let table = insn.pc_value();
        let mut targets = Vec::with_capacity(count as usize);
        let mut slots = Vec::new();
        for i in 0..count {
            let slot = table + i * 4;
            if is_add {
                // each slot is a branch instruction, decoded as part of the function
                targets.push(slot);
            } else {
                let target = self.image.value(slot)?;
                if target & 1 != 0 {
                    return None; // interworking into Thumb; not this idiom
                }
                slots.push(slot);
                targets.push(target);
            }
        }
        data.extend(slots);
        Some(targets)
    }
}

/// Discovery summary for reporting.
pub struct Discovery {
    pub analysis: Analysis,
    /// Functions reachable by direct calls (and resolved veneers) from the entry point.
    pub direct: usize,
    pub rejected_arm: usize,
    pub rejected_thumb: usize,
    pub noreturn: HashSet<u32>,
    /// Discovery passes run until the noreturn set stopped changing.
    pub passes: usize,
}

/// Full discovery: direct calls from the entry point, then pointer seeding, repeated with
/// an updated set of noreturn functions until that set is stable.
pub fn discover(image: &Image) -> Discovery {
    discover_with(image, &mut || Ok(())).expect("non-cancellable discovery")
}

/// Same analysis as the desktop command, with cooperative cancellation during
/// function discovery and between rounds of pointer seeding.
pub fn discover_with(image: &Image, checkpoint: &mut dyn FnMut() -> Result<(), String>) -> Result<Discovery, String> {
    let mut noreturn = HashSet::new();
    let mut passes = 0;
    loop {
        checkpoint()?;
        passes += 1;
        let mut d = Discoverer::new(image, &noreturn);
        if let Some(entry) = image.entry {
            d.add_entry(entry, false);
        }
        d.run_with(checkpoint)?;
        // exports: what other modules call, found by no call in this code
        d.add_candidates(&image.seeds);
        d.run_with(checkpoint)?;

        // ARM candidates first: their evidence is stronger, and ARM code read as Thumb
        // often decodes cleanly, so Thumb candidates must not claim bytes ARM code owns
        loop {
            checkpoint()?;
            while d.seed_pointers(false) > 0 {
                checkpoint()?;
                d.run_with(checkpoint)?;
            }
            if d.seed_pointers(true) == 0 && !d.add_initializers() {
                break;
            }
            d.run_with(checkpoint)?;
        }
        let (rejected_arm, rejected_thumb) = d.rejected_counts();
        let direct = d.trusted_count();
        let analysis = d.finish();
        let found = noreturn_functions(&analysis.functions);
        if found == noreturn || passes == 10 {
            return Ok(Discovery {
                analysis,
                direct,
                rejected_arm,
                rejected_thumb,
                noreturn,
                passes,
            });
        }
        noreturn = found;
    }
}

/// A function returns if it reaches a return (or an exit we can't see through), or
/// tail-calls a function that returns. Unknown tail-call targets are assumed to return.
fn noreturn_functions(functions: &BTreeMap<u32, Function>) -> HashSet<u32> {
    let mut returns: HashSet<u32> = functions.values().filter(|f| f.exits).map(|f| f.entry).collect();
    loop {
        let before = returns.len();
        for f in functions.values() {
            if !returns.contains(&f.entry)
                && f.tail_calls
                    .iter()
                    .any(|t| returns.contains(t) || !functions.contains_key(t))
            {
                returns.insert(f.entry);
            }
        }
        if returns.len() == before {
            break;
        }
    }
    functions.keys().copied().filter(|e| !returns.contains(e)).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The loop of Inazuma Eleven GO, its table in .text and too short for `relative_pointer_runs`.
    #[test]
    fn static_initializers_are_functions() {
        const BASE: u32 = 0x0010_0000;
        let mut words = vec![
            0xE92D_4070, // 00 push {r4, r5, r6, lr}
            0xE59F_402C, // 04 ldr r4, [pc, #44]  (38)
            0xE08F_4004, // 08 add r4, pc, r4     (pc = 10)
            0xE59F_5028, // 0c ldr r5, [pc, #40]  (3c)
            0xE08F_5005, // 10 add r5, pc, r5     (pc = 18)
            0xEA00_0004, // 14 b 2c
            0xE594_0000, // 18 ldr r0, [r4]
            0xE28F_E004, // 1c add lr, pc, #4
            0xE080_0004, // 20 add r0, r0, r4
            0xE1A0_F000, // 24 mov pc, r0
            0xE284_4004, // 28 add r4, r4, #4
            0xE154_0005, // 2c cmp r4, r5
            0x1AFF_FFF8, // 30 bne 18
            0xE8BD_8070, // 34 pop {r4, r5, r6, pc}
            0x40 - 0x10, // 38 start
            0x48 - 0x18, // 3c end
            0x50 - 0x40, // 40 the table
            0x58 - 0x44, // 44
            0xFFFF_FFFF, // 48
            0xFFFF_FFFF, // 4c
        ];
        // the two functions
        words.extend([0xE350_0000, 0xE12F_FF1E, 0xE350_0000, 0xE12F_FF1E]);
        let bytes: Vec<u8> = words.iter().flat_map(|w: &u32| w.to_le_bytes()).collect();
        let size = bytes.len() as u32;
        let image = Image {
            base: BASE,
            entry: Some(BASE),
            seeds: Vec::new(),
            dynamic: BTreeSet::new(),
            bytes,
            text: crate::image::Segment { addr: BASE, size },
            rodata: crate::image::Segment { addr: 0, size: 0 },
            data: crate::image::Segment { addr: 0, size: 0 },
        };
        let found = discover(&image).analysis.functions;
        assert!(found.contains_key(&(BASE + 0x50)) && found.contains_key(&(BASE + 0x58)));
        let none = HashSet::new();
        let mut d = Discoverer::new(&image, &none);
        // the same loop, explored from its middle
        let e = d.explore(BASE + 0x28, false);
        assert_eq!(e.initializers, [(BASE + 0x50, false), (BASE + 0x58, false)]);
        d.initializers.extend(e.initializers);
        assert!(d.add_initializers());
        d.run();
        assert!(!d.add_initializers() && d.analysis.functions.contains_key(&(BASE + 0x58)));
    }

    #[test]
    fn complementary_branches_do_not_enter_a_literal_pool() {
        const BASE: u32 = 0x0010_0000;
        let image_of = |words: &[u32]| {
            let bytes: Vec<u8> = words.iter().flat_map(|w| w.to_le_bytes()).collect();
            let size = bytes.len() as u32;
            Image {
                base: BASE, entry: None, seeds: Vec::new(), dynamic: BTreeSet::new(), bytes,
                text: crate::image::Segment { addr: BASE, size },
                rodata: crate::image::Segment { addr: 0, size: 0 },
                data: crate::image::Segment { addr: 0, size: 0 },
            }
        };
        // Synthetic ARM compiler idiom: this is not copied from a game. The LDR identifies the
        // literal, and BHS / BLO are exhaustive because the two intervening ops preserve NZCV.
        let words = [
            0xE59F_0010, // 00 ldr r0, [pc, #16] (18)
            0xE351_0002, // 04 cmp r1, #2
            0x2A00_0003, // 08 bhs 1c
            0x33A0_2000, // 0c movlo r2, #0
            0x35C3_2000, // 10 strblo r2, [r3]
            0x3A00_0000, // 14 blo 1c
            0xFFFF_FFFF, // 18 literal, unreachable
            0xE12F_FF1E, // 1c bx lr
        ];
        let none = HashSet::new();
        let image = image_of(&words);
        let mut d = Discoverer::new(&image, &none);
        let first = d.explore(BASE, false);
        assert!(first.issues.iter().any(|i| i.kind == IssueKind::Undecodable && i.addr == BASE + 0x18));
        assert_eq!(complementary_fallthroughs(&first, &none), BTreeSet::from([BASE + 0x14]));
        d.untrusted.push((BASE, false));
        d.run();
        let f = &d.analysis.functions[&BASE];
        assert!(f.insns.contains_key(&(BASE + 0x14)) && !f.insns.contains_key(&(BASE + 0x18)));
        assert!(d.analysis.issues.is_empty());

        let mut changed_flags = words;
        changed_flags[3] = 0x33B0_2000; // movslo r2, #0: flags may change, no proof
        let image = image_of(&changed_flags);
        let d = Discoverer::new(&image, &none);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &none).is_empty());

        let mut not_a_literal = words;
        not_a_literal[0] = 0xE1A0_0000; // nop, no independent reference to the data
        let image = image_of(&not_a_literal);
        let d = Discoverer::new(&image, &none);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &none).is_empty());

        // A separate branch enters between BHS and BLO, bypassing the first condition.
        let mut alternate = vec![0x1A00_0002]; // 00 bne 10
        alternate.extend(words);
        let image = image_of(&alternate);
        let d = Discoverer::new(&image, &none);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &none).is_empty());
    }

    #[test]
    fn a_call_that_never_returns_ends_a_routine_before_its_literals() {
        const BASE: u32 = 0x0010_0000;
        let image_of = |words: &[u32]| {
            let bytes: Vec<u8> = words.iter().flat_map(|w| w.to_le_bytes()).collect();
            let size = bytes.len() as u32;
            Image {
                base: BASE, entry: None, seeds: Vec::new(), dynamic: BTreeSet::new(), bytes,
                text: crate::image::Segment { addr: BASE, size },
                rodata: crate::image::Segment { addr: 0, size: 0 },
                data: crate::image::Segment { addr: 0, size: 0 },
            }
        };
        // Synthetic: a null check whose failure never returns, then a tail call on the other
        // condition. The first literal decodes as an instruction, the second does not.
        let words = [
            0xE59F_2014, // 00 ldr r2, [pc, #20] (1c)
            0xE59F_3014, // 04 ldr r3, [pc, #20] (20)
            0xE350_0000, // 08 cmp r0, #0
            0x0B00_0005, // 0c bleq 28
            0x1D90_0A00, // 10 vldrne s0, [r0]
            0x13A0_1002, // 14 movne r1, #2
            0x1A00_0001, // 18 bne 24
            0x0000_0000, // 1c literal, reads as andeq r0, r0, r0
            0xFFFF_FFFF, // 20 literal
            0xE12F_FF1E, // 24 bx lr
            0xEAFF_FFFE, // 28 b 28
        ];
        let abort = HashSet::from([BASE + 0x28]);
        let image = image_of(&words);
        let mut d = Discoverer::new(&image, &abort);
        let first = d.explore(BASE, false);
        assert!(first.issues.iter().any(|i| i.kind == IssueKind::Undecodable && i.addr == BASE + 0x20));
        assert_eq!(complementary_fallthroughs(&first, &abort), BTreeSet::from([BASE + 0x18]));
        d.untrusted.push((BASE, false));
        d.run();
        let f = &d.analysis.functions[&BASE];
        assert!(f.insns.contains_key(&(BASE + 0x18)) && !f.insns.contains_key(&(BASE + 0x1C)));
        assert!(d.analysis.issues.is_empty());

        // a call that may return leaves the flags unknown
        let none = HashSet::new();
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &none).is_empty());

        // the same condition twice proves nothing
        let mut other_condition = words;
        other_condition[3] = 0x1B00_0005; // blne 28
        let image = image_of(&other_condition);
        let d = Discoverer::new(&image, &abort);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &abort).is_empty());

        // nothing says the first word after the branch is data
        let mut not_a_literal = words;
        not_a_literal[0] = 0xE1A0_0000; // nop
        let image = image_of(&not_a_literal);
        let d = Discoverer::new(&image, &abort);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &abort).is_empty());

        // a jump into the literals is another way there
        let mut into_literals = vec![0x3A00_0006]; // 00 blo 20
        into_literals.extend(words);
        let abort = HashSet::from([BASE + 0x2C]);
        let image = image_of(&into_literals);
        let d = Discoverer::new(&image, &abort);
        assert!(complementary_fallthroughs(&d.explore(BASE, false), &abort).is_empty());
    }

    #[test]
    fn flow_requires_ia_and_no_psr_for_multi_pop_return() {
        let ldmia_sp_pc = arm::decode(0x100000, 0xE8BD_8010).expect("LDMIA sp!, {r4, pc}");
        assert!(matches!(flow(&ldmia_sp_pc), Flow::Return { also_next: false }));

        let ldmdb_sp_pc = arm::decode(0x100000, 0xE93D_8010).expect("LDMDB sp!, {r4, pc}");
        assert!(matches!(flow(&ldmdb_sp_pc), Flow::IndirectJump { also_next: false }));

        let ldmia_sp_pc_psr = arm::decode(0x100000, 0xE8FD_8010).expect("LDMIA sp!, {r4, pc}^");
        assert!(matches!(flow(&ldmia_sp_pc_psr), Flow::IndirectJump { also_next: false }));
    }
}

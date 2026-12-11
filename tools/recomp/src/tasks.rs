//! Level-5's cooperative task system (Inazuma Eleven's engine, from the DS to the 3DS), found by
//! its code and replaced with runtime calls.
//!
//! Copyright (c) 2026 NassCT.
//!
//! The engine runs up to 16 tasks, each on its own guest stack. Task_RunAll gives each live task
//! a turn; a task hands control back with Task_Yield and ends with Task_Exit. They switch by
//! storing sp in a table and popping a return address off the other stack, which recompiled code
//! (where a guest call is a C call) can't follow. So these functions become calls into the
//! runtime (runtime/src/hle/task.cpp), which runs each task on a host fiber, as the DS engine of
//! IE Recomp does.

use crate::discover::Analysis;
use crate::image::Image;
use std::collections::BTreeMap;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    RunAll = 1,
    Yield = 2,
    Exit = 3,
    /// pushes r0-r11 and lr, yields, then pops them and returns
    YieldSaving = 4,
}

/// A replaced function: its kind, and where its code keeps the addresses of the index of the
/// running task and of the table of saved stack pointers (literal pool words, read at run time
/// as the module loader relocated them).
#[derive(Clone, Copy, Debug)]
pub struct Hook {
    pub kind: Kind,
    pub current_literal: u32,
    pub table_literal: u32,
}

/// `text` of the function's instructions from `entry`, `n` of them, as disassembly; literal
/// loads `ldr rX, [<addr>]` come back as `ldr rX, [L]` with their addresses in order
fn shape(image: &Image, analysis: &Analysis, entry: u32, n: usize) -> Option<(Vec<String>, Vec<u32>)> {
    let f = analysis.functions.get(&entry)?;
    let mut text = Vec::new();
    let mut literals = Vec::new();
    for insn in f.insns.values().take(n) {
        let mut t = insn.to_string();
        if let Some(rest) = t.strip_prefix("ldr ") {
            if let Some((reg, addr)) = rest.split_once(", [0x") {
                if let Ok(a) = u32::from_str_radix(addr.trim_end_matches(']'), 16) {
                    literals.push(a);
                    t = format!("ldr {reg}, [L]");
                }
            }
        }
        text.push(t);
    }
    let _ = image;
    (text.len() == n).then_some((text, literals))
}

const YIELD: [&str; 12] = [
    "str lr, [sp, #-4]!",
    "ldr r2, [L]",
    "ldr r0, [r2]",
    "add r0, r0, r0",
    "add r0, r0, r0",
    "ldr r2, [L]",
    "add r2, r2, r0",
    "str sp, [r2]",
    "ldr r2, [L]",
    "ldr sp, [r2]",
    "ldr lr, [sp], #4",
    "bx lr",
];

const EXIT: [&str; 12] = [
    "ldr r2, [L]",
    "ldr r0, [r2]",
    "add r0, r0, r0",
    "add r0, r0, r0",
    "ldr r2, [L]",
    "add r2, r2, r0",
    "mov r0, #0",
    "str r0, [r2]",
    "ldr r2, [L]",
    "ldr sp, [r2]",
    "ldr lr, [sp], #4",
    "bx lr",
];

const RUN_ALL: [&str; 6] = ["mov r1, #0", "ldr r2, [L]", "ldr r0, [L]", "str r1, [r0]", "ldr r0, [r2]", "tst r0, r0"];

const SAVING: [&str; 13] = [
    "str lr, [sp, #-4]!",
    "str r11, [sp, #-4]!",
    "str r10, [sp, #-4]!",
    "str r9, [sp, #-4]!",
    "str r8, [sp, #-4]!",
    "str r7, [sp, #-4]!",
    "str r6, [sp, #-4]!",
    "str r5, [sp, #-4]!",
    "str r4, [sp, #-4]!",
    "str r3, [sp, #-4]!",
    "str r2, [sp, #-4]!",
    "str r1, [sp, #-4]!",
    "str r0, [sp, #-4]!",
];

/// The task system's functions in this code, if it has them.
pub fn find(image: &Image, analysis: &Analysis) -> BTreeMap<u32, Hook> {
    let mut hooks = BTreeMap::new();
    let matches = |entry: u32, pattern: &[&str]| -> Option<Vec<u32>> {
        let (text, literals) = shape(image, analysis, entry, pattern.len())?;
        (text.iter().map(String::as_str).eq(pattern.iter().copied())).then_some(literals)
    };
    for &entry in analysis.functions.keys() {
        if let Some(l) = matches(entry, &YIELD) {
            hooks.insert(entry, Hook { kind: Kind::Yield, current_literal: l[0], table_literal: l[1] });
        } else if let Some(l) = matches(entry, &EXIT) {
            hooks.insert(entry, Hook { kind: Kind::Exit, current_literal: l[0], table_literal: l[1] });
        } else if let Some(l) = matches(entry, &RUN_ALL) {
            hooks.insert(entry, Hook { kind: Kind::RunAll, current_literal: l[1], table_literal: l[0] });
        }
    }
    // the saving yield: the pushes, then a call to Task_Yield
    let yields: BTreeMap<u32, Hook> = hooks.iter().filter(|(_, h)| h.kind == Kind::Yield).map(|(a, h)| (*a, *h)).collect();
    for f in analysis.functions.values() {
        if matches(f.entry, &SAVING).is_none() {
            continue;
        }
        let call = f.insns.values().nth(SAVING.len()).map(|i| i.to_string());
        for (&y, h) in &yields {
            if call.as_deref() == Some(&format!("bl {y:#x}")) {
                hooks.insert(f.entry, Hook { kind: Kind::YieldSaving, ..*h });
            }
        }
    }
    // a game without the whole system keeps its code as it is
    let has = |k: Kind| hooks.values().any(|h| h.kind == k);
    if !(has(Kind::RunAll) && has(Kind::Yield) && has(Kind::Exit)) {
        hooks.clear();
    }
    hooks
}

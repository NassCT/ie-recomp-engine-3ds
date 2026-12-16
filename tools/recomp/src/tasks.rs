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

/// `text` of the function's instructions starting at `entry`, `n` contiguous ones, as disassembly;
/// literal loads `ldr rX, [<addr>]` come back as `ldr rX, [L]` with their addresses in order.
fn shape(image: &Image, analysis: &Analysis, entry: u32, n: usize) -> Option<(Vec<String>, Vec<u32>)> {
    let f = analysis.functions.get(&entry)?;
    let mut text = Vec::with_capacity(n);
    let mut literals = Vec::new();
    let mut expected = entry;
    for insn in f.insns.range(entry..).map(|(_, insn)| insn).take(n) {
        if insn.addr != expected {
            return None;
        }
        expected = expected.checked_add(insn.size as u32)?;
        let mut t = insn.to_string();
        if let Some(rest) = t.strip_prefix("ldr ")
            && let Some((reg, addr)) = rest.split_once(", [0x")
            && let Ok(a) = u32::from_str_radix(addr.trim_end_matches(']'), 16)
        {
            // Ensure the literal pool slot actually exists in the loaded image.
            image.u32(a)?;
            literals.push(a);
            t = format!("ldr {reg}, [L]");
        }
        text.push(t);
    }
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
        if let Some(l) = matches(entry, &YIELD)
            && let [cur, tbl, ..] = l.as_slice()
        {
            hooks.insert(entry, Hook { kind: Kind::Yield, current_literal: *cur, table_literal: *tbl });
        } else if let Some(l) = matches(entry, &EXIT)
            && let [cur, tbl, ..] = l.as_slice()
        {
            hooks.insert(entry, Hook { kind: Kind::Exit, current_literal: *cur, table_literal: *tbl });
        } else if let Some(l) = matches(entry, &RUN_ALL)
            && let [tbl, cur, ..] = l.as_slice()
        {
            hooks.insert(entry, Hook { kind: Kind::RunAll, current_literal: *cur, table_literal: *tbl });
        }
    }
    // the saving yield: the contiguous pushes from entry, immediately followed by a call to Task_Yield
    let yields: BTreeMap<u32, Hook> = hooks.iter().filter(|(_, h)| h.kind == Kind::Yield).map(|(a, h)| (*a, *h)).collect();
    for f in analysis.functions.values() {
        if matches(f.entry, &SAVING).is_none() {
            continue;
        }
        let Some(call_addr) = f.entry.checked_add((SAVING.len() as u32) * 4) else {
            continue;
        };
        let call = f.insns.get(&call_addr).map(|i| i.to_string());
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::arm;
    use crate::discover::Function;
    use crate::image::Segment;
    use std::collections::BTreeSet;

    fn ldr_pc(reg: u32, insn_addr: u32, literal_addr: u32) -> u32 {
        let imm = literal_addr - (insn_addr + 8);
        0xE59F_0000 | (reg << 12) | imm
    }

    fn bl_to(insn_addr: u32, target: u32) -> u32 {
        let diff = target.wrapping_sub(insn_addr + 8) >> 2;
        0xEB00_0000 | (diff & 0x00FF_FFFF)
    }

    fn func_from_words(entry: u32, words: &[(u32, u32)]) -> Function {
        let mut insns = BTreeMap::new();
        for &(addr, word) in words {
            insns.insert(addr, arm::decode(addr, word).expect("ARM instruction decodes"));
        }
        Function {
            entry,
            thumb: false,
            insns,
            jump_tables: Vec::new(),
            exits: true,
            tail_calls: Vec::new(),
            resolved: BTreeMap::new(),
            manual_calls: BTreeMap::new(),
        }
    }

    fn build_task_fixture() -> (Image, Analysis) {
        let base = 0x0010_0000u32;
        let lit_cur = base + 0x0180;
        let lit_tbl = base + 0x0184;
        let lit_sp = base + 0x0188;

        let yield_entry = base + 0x0000;
        let yield_words = [
            (yield_entry + 0x00, 0xE52D_E004), // str lr, [sp, #-4]!
            (yield_entry + 0x04, ldr_pc(2, yield_entry + 0x04, lit_cur)),
            (yield_entry + 0x08, 0xE592_0000), // ldr r0, [r2]
            (yield_entry + 0x0C, 0xE080_0000), // add r0, r0, r0
            (yield_entry + 0x10, 0xE080_0000), // add r0, r0, r0
            (yield_entry + 0x14, ldr_pc(2, yield_entry + 0x14, lit_tbl)),
            (yield_entry + 0x18, 0xE082_2000), // add r2, r2, r0
            (yield_entry + 0x1C, 0xE582_D000), // str sp, [r2]
            (yield_entry + 0x20, ldr_pc(2, yield_entry + 0x20, lit_sp)),
            (yield_entry + 0x24, 0xE592_D000), // ldr sp, [r2]
            (yield_entry + 0x28, 0xE49D_E004), // ldr lr, [sp], #4
            (yield_entry + 0x2C, 0xE12F_FF1E), // bx lr
        ];

        let exit_entry = base + 0x0040;
        let exit_words = [
            (exit_entry + 0x00, ldr_pc(2, exit_entry + 0x00, lit_cur)),
            (exit_entry + 0x04, 0xE592_0000), // ldr r0, [r2]
            (exit_entry + 0x08, 0xE080_0000), // add r0, r0, r0
            (exit_entry + 0x0C, 0xE080_0000), // add r0, r0, r0
            (exit_entry + 0x10, ldr_pc(2, exit_entry + 0x10, lit_tbl)),
            (exit_entry + 0x14, 0xE082_2000), // add r2, r2, r0
            (exit_entry + 0x18, 0xE3A0_0000), // mov r0, #0
            (exit_entry + 0x1C, 0xE582_0000), // str r0, [r2]
            (exit_entry + 0x20, ldr_pc(2, exit_entry + 0x20, lit_sp)),
            (exit_entry + 0x24, 0xE592_D000), // ldr sp, [r2]
            (exit_entry + 0x28, 0xE49D_E004), // ldr lr, [sp], #4
            (exit_entry + 0x2C, 0xE12F_FF1E), // bx lr
        ];

        let run_all_entry = base + 0x0080;
        let run_all_words = [
            (run_all_entry + 0x00, 0xE3A0_1000), // mov r1, #0
            (run_all_entry + 0x04, ldr_pc(2, run_all_entry + 0x04, lit_tbl)),
            (run_all_entry + 0x08, ldr_pc(0, run_all_entry + 0x08, lit_cur)),
            (run_all_entry + 0x0C, 0xE580_1000), // str r1, [r0]
            (run_all_entry + 0x10, 0xE592_0000), // ldr r0, [r2]
            (run_all_entry + 0x14, 0xE110_0000), // tst r0, r0
        ];

        // Include an absorbed instruction below `saving_entry` to verify range(entry..) starts at entry!
        let saving_entry = base + 0x00C0;
        let mut saving_words = vec![(saving_entry - 4, 0xE1A0_0000)]; // absorbed mov r0, r0 below entry
        saving_words.push((saving_entry, 0xE52D_E004)); // str lr, [sp, #-4]!
        for idx in 0..12u32 {
            let reg = 11 - idx;
            saving_words.push((saving_entry + 4 * (idx + 1), 0xE52D_0004 | (reg << 12)));
        }
        let call_addr = saving_entry + 13 * 4;
        saving_words.push((call_addr, bl_to(call_addr, yield_entry)));

        let mut functions = BTreeMap::new();
        functions.insert(yield_entry, func_from_words(yield_entry, &yield_words));
        functions.insert(exit_entry, func_from_words(exit_entry, &exit_words));
        functions.insert(run_all_entry, func_from_words(run_all_entry, &run_all_words));
        functions.insert(saving_entry, func_from_words(saving_entry, &saving_words));

        let image = Image {
            base,
            entry: Some(base),
            seeds: Vec::new(),
            dynamic: BTreeSet::new(),
            bytes: vec![0u8; 0x200],
            text: Segment { addr: base, size: 0x200 },
            rodata: Segment { addr: 0, size: 0 },
            data: Segment { addr: 0, size: 0 },
        };
        let analysis = Analysis {
            functions,
            issues: Vec::new(),
            rejections: Vec::new(),
            data_words: BTreeSet::new(),
            pc_relative: BTreeSet::new(),
            pops_caller: BTreeSet::new(),
        };
        (image, analysis)
    }

    #[test]
    fn finds_complete_task_system_even_with_absorbed_insn_before_entry() {
        let (image, analysis) = build_task_fixture();
        let hooks = find(&image, &analysis);
        assert_eq!(hooks.len(), 4);
        assert_eq!(hooks[&0x0010_0000].kind, Kind::Yield);
        assert_eq!(hooks[&0x0010_0040].kind, Kind::Exit);
        assert_eq!(hooks[&0x0010_0080].kind, Kind::RunAll);
        assert_eq!(hooks[&0x0010_00C0].kind, Kind::YieldSaving);
        assert_eq!(hooks[&0x0010_0000].current_literal, 0x0010_0180);
        assert_eq!(hooks[&0x0010_0000].table_literal, 0x0010_0184);
        assert_eq!(hooks[&0x0010_0080].current_literal, 0x0010_0180);
        assert_eq!(hooks[&0x0010_0080].table_literal, 0x0010_0184);
    }

    #[test]
    fn rejects_non_contiguous_or_oob_literal_task_hooks() {
        // Out-of-bounds literal pool: shrink image.bytes so literal pool at +0x180 is outside image
        let (mut short_img, analysis) = build_task_fixture();
        short_img.bytes.truncate(0x100);
        assert!(find(&short_img, &analysis).is_empty());

        // Non-contiguous instructions inside RunAll: drop one instruction in the middle -> incomplete system
        let (image, mut broken) = build_task_fixture();
        broken.functions.get_mut(&0x0010_0080).unwrap().insns.remove(&0x0010_0088);
        assert!(find(&image, &broken).is_empty());
    }
}

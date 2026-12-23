#pragma once
// The report of a crash, in the session log (logs/sessions/) and on stderr: what stopped the program
// (a memory fault, an abort, an exception nobody caught), where in the program and in the game, the
// call stack, then the session's end line. A player's bug report holds the log, so it holds this.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

// for the whole process, once, before any other thread
void install_fault_handler();
// this thread's reports get a stack of their own: guest code that ran out of its stack is reported too
// (Linux and macOS; called by the threads that run guest code)
void use_fault_stack();

/* Compiled into each game module with its generated code (see recomp_module.h): the runtime
   entry points the generated code calls, forwarded to the host that loaded the module. */
#include "recomp_module.h"

#if defined(_WIN32)
#define MODULE_EXPORT __declspec(dllexport)
#else
#define MODULE_EXPORT __attribute__((visibility("default")))
#endif

uint8_t *recomp_mem;
volatile uint32_t *recomp_preempt_flag;
static ClockworkHost host;

void recomp_svc(Ctx *ctx, uint32_t imm, uint32_t addr) { host.svc(ctx, imm, addr); }
void recomp_call_indirect(Ctx *ctx, uint32_t target) { host.call_indirect(ctx, target); }
void recomp_unhandled(Ctx *ctx, uint32_t addr, const char *what) { host.unhandled(ctx, addr, what); }
void recomp_coproc(Ctx *ctx, uint32_t addr, uint32_t raw) { host.coproc(ctx, addr, raw); }
void recomp_trace_enter(const Ctx *ctx, uint32_t addr) { host.trace_enter(ctx, addr); }
void recomp_preempt(Ctx *ctx) { host.preempt(ctx); }
void recomp_task(Ctx *ctx, uint32_t kind, uint32_t current, uint32_t table) { host.task(ctx, kind, current, table); }

MODULE_EXPORT const ClockworkGame *clockwork_module(const ClockworkHost *h) {
    static ClockworkGame game;
    if (!h || h->version != CLOCKWORK_MODULE_VERSION) return NULL;
    host = *h;
    recomp_mem = h->mem;
    recomp_preempt_flag = h->preempt_flag;
    game.version = CLOCKWORK_MODULE_VERSION;
    game.functions = recomp_functions;
    game.function_count = recomp_function_count;
    game.cro_modules = recomp_cro_modules;
    game.cro_module_count = recomp_cro_module_count;
    return &game;
}

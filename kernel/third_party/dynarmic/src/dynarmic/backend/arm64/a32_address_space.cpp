/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/backend/arm64/a32_address_space.h"

#include <cstring>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/abi.h"
#include "dynarmic/backend/arm64/devirtualize.h"
#include "dynarmic/backend/arm64/emit_arm64.h"
#include "dynarmic/backend/arm64/stack_layout.h"
#include "dynarmic/common/cast_util.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/frontend/A32/translate/a32_translate.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/exclusive_monitor.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"

namespace Dynarmic::Backend::Arm64 {

template<auto mfp, typename T>
static void* EmitCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    void* target = code.xptr<void*>();
    code.LDR(X0, l_this);
    code.LDR(Xscratch0, l_addr);
    code.BR(Xscratch0);

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedReadCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    constexpr u64 save_regs = ABI_CALLER_SAVE & ~ToRegList(Xscratch0);

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, 0);
    code.LDR(X0, l_this);
    code.MOV(X1, Xscratch0);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    code.MOV(Xscratch0, X0);
    ABI_PopRegisters(code, save_regs, 0);
    code.RET();

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

template<auto callback, typename T>
static void* EmitExclusiveReadCallTrampoline(oaknut::CodeGenerator& code, const A32::UserConfig& conf) {
    using namespace oaknut::util;

    oaknut::Label l_addr, l_this;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr) -> T {
        return conf.global_monitor->ReadAndMark<T>(conf.processor_id, vaddr, [&]() -> T {
            return (conf.callbacks->*callback)(vaddr);
        });
    };

    void* target = code.xptr<void*>();
    code.LDR(X0, l_this);
    code.LDR(Xscratch0, l_addr);
    code.BR(Xscratch0);

    code.align(8);
    code.l(l_this);
    code.dx(mcl::bit_cast<u64>(&conf));
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

template<auto mfp, typename T>
static void* EmitWrappedWriteCallTrampoline(oaknut::CodeGenerator& code, T* this_) {
    using namespace oaknut::util;

    const auto info = Devirtualize<mfp>(this_);

    oaknut::Label l_addr, l_this;

    constexpr u64 save_regs = ABI_CALLER_SAVE;

    void* target = code.xptr<void*>();
    ABI_PushRegisters(code, save_regs, 0);
    code.LDR(X0, l_this);
    code.MOV(X1, Xscratch0);
    code.MOV(X2, Xscratch1);
    code.LDR(Xscratch0, l_addr);
    code.BLR(Xscratch0);
    ABI_PopRegisters(code, save_regs, 0);
    code.RET();

    code.align(8);
    code.l(l_this);
    code.dx(info.this_ptr);
    code.l(l_addr);
    code.dx(info.fn_ptr);

    return target;
}

template<auto callback, typename T>
static void* EmitExclusiveWriteCallTrampoline(oaknut::CodeGenerator& code, const A32::UserConfig& conf) {
    using namespace oaknut::util;

    oaknut::Label l_addr, l_this;

    auto fn = [](const A32::UserConfig& conf, A32::VAddr vaddr, T value) -> u32 {
        return conf.global_monitor->DoExclusiveOperation<T>(conf.processor_id, vaddr,
                                                            [&](T expected) -> bool {
                                                                return (conf.callbacks->*callback)(vaddr, value, expected);
                                                            })
                 ? 0
                 : 1;
    };

    void* target = code.xptr<void*>();
    code.LDR(X0, l_this);
    code.LDR(Xscratch0, l_addr);
    code.BR(Xscratch0);

    code.align(8);
    code.l(l_this);
    code.dx(mcl::bit_cast<u64>(&conf));
    code.l(l_addr);
    code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));

    return target;
}

A32AddressSpace::A32AddressSpace(const A32::UserConfig& conf)
        : AddressSpace(conf.code_cache_size)
        , conf(conf)
        , fast_dispatch_table(std::make_unique<std::array<FastDispatchEntry, FastDispatchTableSize>>()) {
    ASSERT(!conf.leave_on_fastmem_failure || (conf.check_halt_on_memory_access && !conf.recompile_on_fastmem_failure));
    EmitPrelude();
}

IR::Block A32AddressSpace::GenerateIR(IR::LocationDescriptor descriptor) const {
    IR::Block ir_block = A32::Translate(A32::LocationDescriptor{descriptor}, conf.callbacks, {conf.arch_version, conf.define_unpredictable_behaviour, conf.hook_hint_instructions, &conf.coprocessors, conf.host});

    Optimization::PolyfillPass(ir_block, {});
    Optimization::NamingPass(ir_block);
    if (conf.HasOptimization(OptimizationFlag::GetSetElimination)) {
        Optimization::A32GetSetElimination(ir_block, {.convert_nzc_to_nz = true, .precise_memory = conf.check_halt_on_memory_access});
        Optimization::DeadCodeElimination(ir_block);
    }
    if (conf.HasOptimization(OptimizationFlag::ConstProp)) {
        Optimization::A32ConstantMemoryReads(ir_block, conf.callbacks);
        Optimization::ConstantPropagation(ir_block);
        Optimization::DeadCodeElimination(ir_block);
    }
    Optimization::IdentityRemovalPass(ir_block);
    // PocketNT: no VerificationPass, which looks for mistakes of the passes above

    return ir_block;
}

void A32AddressSpace::ClearFastDispatchTable() {
    for (auto& e : *fast_dispatch_table) {
        e.location_descriptor = ~u64{0};
        e.code_ptr = nullptr;
    }
}

void A32AddressSpace::OnInvalidate(const std::vector<u32>& gone) {
    for (const u32 target : gone) {
        const u64 val = targets[target].location.Value();
        auto& entry = (*fast_dispatch_table)[FastDispatchSlot(val)];
        if (entry.location_descriptor == val) {
            entry.location_descriptor = ~u64{0};
            entry.code_ptr = nullptr;
        }
    }
}

void A32AddressSpace::ClearCache() {
    AddressSpace::ClearCache();
    ClearFastDispatchTable();
    pages.clear();
    longest = 1;
}

void A32AddressSpace::InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges) {
    std::vector<u32> gone;
    for (const auto& interval : ranges) {
        const u32 first = boost::icl::first(interval), last = boost::icl::last(interval);
        const auto take = [&](u32& list) {
            for (u32* i = &list; *i != kNone;) {
                Block& block = blocks[*i];
                const u32 pc = static_cast<u32>(targets[block.target].location.Value());
                if (pc > last || u64{pc} + block.size <= first) {
                    i = &block.next;
                    continue;
                }
                gone.push_back(block.target);
                *i = block.next;
            }
        };
        const u32 first_page = (first - std::min(first, longest - 1)) >> page_bits, last_page = last >> page_bits;
        if (last_page - first_page >= pages.size()) {
            for (auto it = pages.begin(); it != pages.end(); ++it) {
                take(it.value());
            }
            continue;
        }
        for (u32 page = first_page; page <= last_page; ++page) {
            if (auto it = pages.find(page); it != pages.end()) {
                take(it.value());
            }
        }
    }
    Invalidate(gone);
}

void A32AddressSpace::EmitPrelude() {
    using namespace oaknut::util;

    UnprotectCodeMemory();

    prelude_info.read_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, conf.callbacks);
    prelude_info.read_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, conf.callbacks);
    prelude_info.read_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, conf.callbacks);
    prelude_info.read_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_8 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead8>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_16 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead16>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_32 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead32>(code, conf.callbacks);
    prelude_info.wrapped_read_memory_64 = EmitWrappedReadCallTrampoline<&A32::UserCallbacks::MemoryRead64>(code, conf.callbacks);
    prelude_info.exclusive_read_memory_8 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead8, u8>(code, conf);
    prelude_info.exclusive_read_memory_16 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead16, u16>(code, conf);
    prelude_info.exclusive_read_memory_32 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead32, u32>(code, conf);
    prelude_info.exclusive_read_memory_64 = EmitExclusiveReadCallTrampoline<&A32::UserCallbacks::MemoryRead64, u64>(code, conf);
    prelude_info.write_memory_8 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, conf.callbacks);
    prelude_info.write_memory_16 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, conf.callbacks);
    prelude_info.write_memory_32 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, conf.callbacks);
    prelude_info.write_memory_64 = EmitCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_8 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite8>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_16 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite16>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_32 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite32>(code, conf.callbacks);
    prelude_info.wrapped_write_memory_64 = EmitWrappedWriteCallTrampoline<&A32::UserCallbacks::MemoryWrite64>(code, conf.callbacks);
    prelude_info.exclusive_write_memory_8 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive8, u8>(code, conf);
    prelude_info.exclusive_write_memory_16 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive16, u16>(code, conf);
    prelude_info.exclusive_write_memory_32 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive32, u32>(code, conf);
    prelude_info.exclusive_write_memory_64 = EmitExclusiveWriteCallTrampoline<&A32::UserCallbacks::MemoryWriteExclusive64, u64>(code, conf);
    prelude_info.call_svc = EmitCallTrampoline<&A32::UserCallbacks::CallSVC>(code, conf.callbacks);
    prelude_info.exception_raised = EmitCallTrampoline<&A32::UserCallbacks::ExceptionRaised>(code, conf.callbacks);
    prelude_info.isb_raised = EmitCallTrampoline<&A32::UserCallbacks::InstructionSynchronizationBarrierRaised>(code, conf.callbacks);
    prelude_info.add_ticks = EmitCallTrampoline<&A32::UserCallbacks::AddTicks>(code, conf.callbacks);
    prelude_info.get_ticks_remaining = EmitCallTrampoline<&A32::UserCallbacks::GetTicksRemaining>(code, conf.callbacks);

    oaknut::Label return_from_run_code, l_return_to_dispatcher;

    prelude_info.run_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(X19, X0);
        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }

        if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
            code.LDR(Xscratch0, l_return_to_dispatcher);
            for (size_t i = 0; i < RSBCount; i++) {
                code.STR(Xscratch0, SP, offsetof(StackLayout, rsb) + offsetof(RSBEntry, code_ptr) + i * sizeof(RSBEntry));
            }
        }

        if (conf.enable_cycle_counting) {
            code.BL(prelude_info.get_ticks_remaining);
            code.MOV(Xticks, X0);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);
        code.MSR(oaknut::SystemReg::FPSR, XZR);

        code.LDAR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);

        code.BR(X19);
    }

    prelude_info.step_code = code.xptr<PreludeInfo::RunCodeFuncType>();
    {
        ABI_PushRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));

        code.MOV(X19, X0);
        code.MOV(Xstate, X1);
        code.MOV(Xhalt, X2);
        if (conf.page_table) {
            code.MOV(Xpagetable, mcl::bit_cast<u64>(conf.page_table));
        }
        if (conf.fastmem_pointer) {
            code.MOV(Xfastmem, *conf.fastmem_pointer);
        }

        if (conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
            code.LDR(Xscratch0, l_return_to_dispatcher);
            for (size_t i = 0; i < RSBCount; i++) {
                code.STR(Xscratch0, SP, offsetof(StackLayout, rsb) + offsetof(RSBEntry, code_ptr) + i * sizeof(RSBEntry));
            }
        }

        if (conf.enable_cycle_counting) {
            code.MOV(Xticks, 1);
            code.STR(Xticks, SP, offsetof(StackLayout, cycles_to_run));
        }

        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, upper_location_descriptor));
        code.AND(Wscratch0, Wscratch0, 0xffff0000);
        code.MRS(Xscratch1, oaknut::SystemReg::FPCR);
        code.STR(Wscratch1, SP, offsetof(StackLayout, save_host_fpcr));
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);
        code.MSR(oaknut::SystemReg::FPSR, XZR);

        oaknut::Label step_hr_loop;
        code.l(step_hr_loop);
        code.LDAXR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);
        code.ORR(Wscratch0, Wscratch0, static_cast<u32>(HaltReason::Step));
        code.STLXR(Wscratch1, Wscratch0, Xhalt);
        code.CBNZ(Wscratch1, step_hr_loop);

        code.BR(X19);
    }

    prelude_info.return_to_dispatcher = code.xptr<void*>();
    {
        oaknut::Label l_this, l_addr;

        code.LDAR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);

        if (conf.enable_cycle_counting) {
            code.CMP(Xticks, 0);
            code.B(LE, return_from_run_code);
        }

        code.LDR(X0, l_this);
        code.MOV(X1, Xstate);
        code.LDR(Xscratch0, l_addr);
        code.BLR(Xscratch0);
        code.BR(X0);

        const auto fn = [](A32AddressSpace& self, A32JitState& context) -> CodePtr {
            return self.GetOrEmit(context.GetLocationDescriptor());
        };

        code.align(8);
        code.l(l_this);
        code.dx(mcl::bit_cast<u64>(this));
        code.l(l_addr);
        code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));
    }

    prelude_info.fast_dispatch = code.xptr<void*>();
    {
        oaknut::Label l_miss, l_table, l_this, l_addr;

        code.LDAR(Wscratch0, Xhalt);
        code.CBNZ(Wscratch0, return_from_run_code);

        if (conf.enable_cycle_counting) {
            code.CMP(Xticks, 0);
            code.B(LE, return_from_run_code);
        }

        static_assert(offsetof(A32JitState, regs) + 16 * sizeof(u32) == offsetof(A32JitState, upper_location_descriptor));
        code.LDUR(X0, Xstate, offsetof(A32JitState, regs) + 15 * sizeof(u32));

        code.EOR(Xscratch0, X0, X0, LSR, 13);
        code.LSL(Xscratch0, Xscratch0, 3);
        code.AND(Xscratch0, Xscratch0, (FastDispatchTableSize - 1) * sizeof(FastDispatchEntry));

        code.LDR(Xscratch1, l_table);
        code.ADD(Xscratch2, Xscratch1, Xscratch0);
        code.LDP(X1, X2, Xscratch2);

        code.CMP(X0, X1);
        code.B(NE, l_miss);
        code.BR(X2);

        code.l(l_miss);
        code.MOV(X2, Xscratch2);
        code.MOV(X1, Xstate);
        code.LDR(X0, l_this);
        code.LDR(Xscratch0, l_addr);
        code.BLR(Xscratch0);
        code.BR(X0);

        const auto fn = [](A32AddressSpace& self, A32JitState& context, FastDispatchEntry* entry) -> CodePtr {
            const IR::LocationDescriptor desc = context.GetLocationDescriptor();
            const CodePtr ptr = self.GetOrEmit(desc);
            entry->location_descriptor = desc.Value();
            entry->code_ptr = ptr;
            return ptr;
        };

        code.align(8);
        code.l(l_table);
        code.dx(mcl::bit_cast<u64>(fast_dispatch_table->data()));
        code.l(l_this);
        code.dx(mcl::bit_cast<u64>(this));
        code.l(l_addr);
        code.dx(mcl::bit_cast<u64>(Common::FptrCast(fn)));
    }

    prelude_info.return_from_run_code = code.xptr<void*>();
    {
        code.l(return_from_run_code);

        if (conf.enable_cycle_counting) {
            code.LDR(X1, SP, offsetof(StackLayout, cycles_to_run));
            code.SUB(X1, X1, Xticks);
            code.BL(prelude_info.add_ticks);
        }

        // PocketNT: see fpsr_manager.cpp
        code.LDR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));
        code.MRS(Xscratch1, oaknut::SystemReg::FPSR);
        code.ORR(Wscratch0, Wscratch0, Wscratch1);
        code.STR(Wscratch0, Xstate, offsetof(A32JitState, fpsr));

        code.LDR(Wscratch0, SP, offsetof(StackLayout, save_host_fpcr));
        code.MSR(oaknut::SystemReg::FPCR, Xscratch0);

        oaknut::Label exit_hr_loop;
        code.l(exit_hr_loop);
        code.LDAXR(W0, Xhalt);
        code.STLXR(Wscratch0, WZR, Xhalt);
        code.CBNZ(Wscratch0, exit_hr_loop);

        ABI_PopRegisters(code, ABI_CALLEE_SAVE | (1 << 30), sizeof(StackLayout));
        code.RET();
    }

    code.align(8);
    code.l(l_return_to_dispatcher);
    code.dx(mcl::bit_cast<u64>(prelude_info.return_to_dispatcher));

    prelude_info.end_of_prelude = code.offset();

    mem.invalidate(mem.ptr(), prelude_info.end_of_prelude);  // PocketNT: the rest, up to 128 MB, is empty yet
    ProtectCodeMemory();
}

EmitConfig A32AddressSpace::GetEmitConfig() {
    return EmitConfig{
        .optimizations = conf.unsafe_optimizations ? conf.optimizations : conf.optimizations & all_safe_optimizations,

        .hook_isb = conf.hook_isb,

        .cntfreq_el0{},
        .ctr_el0{},
        .dczid_el0{},
        .tpidrro_el0{},
        .tpidr_el0{},

        .check_halt_on_memory_access = conf.check_halt_on_memory_access,

        .page_table_pointer = mcl::bit_cast<u64>(conf.page_table),
        .page_table_address_space_bits = 32,
        .page_table_pointer_mask_bits = conf.page_table_pointer_mask_bits,
        .silently_mirror_page_table = true,
        .absolute_offset_page_table = conf.absolute_offset_page_table,
        .detect_misaligned_access_via_page_table = conf.detect_misaligned_access_via_page_table,
        .only_detect_misalignment_via_page_table_on_page_boundary = conf.only_detect_misalignment_via_page_table_on_page_boundary,

        .fastmem_pointer = conf.fastmem_pointer,
        .recompile_on_fastmem_failure = conf.recompile_on_fastmem_failure,
        .leave_on_fastmem_failure = conf.leave_on_fastmem_failure,
        .fastmem_address_space_bits = 32,
        .silently_mirror_fastmem = true,

        .wall_clock_cntpct = conf.wall_clock_cntpct,
        .enable_cycle_counting = conf.enable_cycle_counting,

        .always_little_endian = conf.always_little_endian,
        .inline_windows_cp15 = conf.inline_windows_cp15,

        .descriptor_to_fpcr = [](const IR::LocationDescriptor& location) { return FP::FPCR{A32::LocationDescriptor{location}.FPSCR().Value()}; },
        .emit_cond = EmitA32Cond,
        .emit_condition_failed_terminal = EmitA32ConditionFailedTerminal,
        .emit_terminal = EmitA32Terminal,
        .emit_check_memory_abort = EmitA32CheckMemoryAbort,

        .state_nzcv_offset = offsetof(A32JitState, cpsr_nzcv),
        .state_fpsr_offset = offsetof(A32JitState, fpsr),
        .state_exclusive_state_offset = offsetof(A32JitState, exclusive_state),
        .state_exclusive_address_offset = offsetof(A32JitState, exclusive_address),
        .state_exclusive_value_offset = offsetof(A32JitState, exclusive_value),

        .coprocessors = conf.coprocessors,

        .very_verbose_debugging_output = conf.very_verbose_debugging_output,
    };
}

void A32AddressSpace::LeaveAt(IR::LocationDescriptor location) {
    const u64 value = A32::LocationDescriptor{location}.SetSingleStepping(false).UniqueHash();
    state->regs[15] = static_cast<u32>(value);
    state->upper_location_descriptor = static_cast<u32>(value >> 32) & ~u32(conf.always_little_endian ? 0x2 : 0);
}

void A32AddressSpace::RegisterNewBasicBlock(const IR::Block& block, const EmittedBlockInfo&) {
    const u32 start = A32::LocationDescriptor{block.Location()}.PC(), end = A32::LocationDescriptor{block.EndLocation()}.PC();
    Block& entry = blocks.back();
    entry.size = end > start ? end - start : 1;  // one without an instruction, where there is no code yet, counts as one byte
    longest = std::max(longest, entry.size);
    u32& list = pages.try_emplace(start >> page_bits, kNone).first.value();
    entry.next = list;
    list = static_cast<u32>(blocks.size() - 1);
}

std::uint64_t A32AddressSpace::ComputeAotAbiHash(const A32::UserConfig& conf) {
    u64 h = 14695981039346656037ull;
    auto mix = [&](u64 v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(0x504E54414F543031ull);  // "PNTAOT01"
    mix(2);                      // format version
    mix(static_cast<u64>(conf.arch_version));
    mix(static_cast<u64>(conf.optimizations));
    mix(conf.unsafe_optimizations ? 1 : 0);
    mix(conf.define_unpredictable_behaviour ? 1 : 0);
    mix(conf.always_little_endian ? 1 : 0);
    mix(conf.enable_cycle_counting ? 1 : 0);
    mix(conf.check_halt_on_memory_access ? 1 : 0);
    mix(conf.fastmem_pointer.has_value() ? 1 : 0);
    mix(conf.recompile_on_fastmem_failure ? 1 : 0);
    mix(conf.leave_on_fastmem_failure ? 1 : 0);
    mix(conf.inline_windows_cp15 ? 1 : 0);
    mix(conf.very_verbose_debugging_output ? 1 : 0);
    mix(conf.global_monitor != nullptr ? 1 : 0);
    mix(conf.page_table != nullptr ? 1 : 0);
    mix((conf.host.crc32 ? 1u : 0u) | (conf.host.aes ? 2u : 0u) | (conf.host.pmull ? 4u : 0u) |
        (conf.host.sha1 ? 8u : 0u) | (conf.host.sha2 ? 16u : 0u));
    mix(sizeof(A32JitState));
    mix(offsetof(A32JitState, regs));
    mix(offsetof(A32JitState, upper_location_descriptor));
    mix(offsetof(A32JitState, cpsr_nzcv));
    mix(offsetof(A32JitState, cpsr_q));
    mix(offsetof(A32JitState, cpsr_jaifm));
    mix(offsetof(A32JitState, cpsr_ge));
    mix(offsetof(A32JitState, ext_regs));
    mix(offsetof(A32JitState, fpsr));
    mix(offsetof(A32JitState, fpsr_nzcv));
    mix(offsetof(A32JitState, exclusive_state));
    mix(offsetof(A32JitState, exclusive_address));
    mix(offsetof(A32JitState, exclusive_value));
    mix(offsetof(A32JitState, tpidrurw));
    mix(sizeof(StackLayout));
    mix(offsetof(StackLayout, rsb));
    mix(offsetof(StackLayout, spill));
    mix(offsetof(StackLayout, rsb_ptr));
    mix(offsetof(StackLayout, check_bit));
    mix(RSBCount);
    mix(static_cast<u64>(LinkTarget::Count));
    mix(FastDispatchTableSize);
    return h;
}

std::uint64_t A32AddressSpace::AotAbiHash() const {
    return ComputeAotAbiHash(conf);
}

void A32AddressSpace::RecordAotBlock(const IR::Block& block, const EmittedBlockInfo& block_info) {
    if (!aot_recording || !block_info.cacheable || !block_info.fastmem_patch_info.empty()) {
        return;
    }
    if (block_info.size < 4 || (block_info.size & 3) != 0 || block_info.size > (256u << 10)) {
        return;
    }
    const u32 start = A32::LocationDescriptor{block.Location()}.PC();
    const u32 end = A32::LocationDescriptor{block.EndLocation()}.PC();
    A32::AotBlock rec;
    rec.location = block.Location().Value();
    rec.guest_size = end > start ? end - start : 1;
    rec.code.resize(block_info.size);
    std::memcpy(rec.code.data(), block_info.entry_point, block_info.size);
    rec.relocs.reserve(block_info.relocations.size());
    for (const auto& r : block_info.relocations) {
        rec.relocs.push_back({static_cast<u32>(r.code_offset), static_cast<u32>(r.target)});
    }
    rec.links.reserve(block_info.block_relocations.size());
    for (const auto& l : block_info.block_relocations) {
        rec.links.push_back({static_cast<u32>(l.code_offset), static_cast<u32>(l.type), l.target.Value()});
    }
    rec.leaving.reserve(block_info.leaving_accesses.size());
    for (const auto& lv : block_info.leaving_accesses) {
        rec.leaving.push_back({static_cast<u32>(lv.code_offset), 0, lv.location.Value()});
    }
    recorded_aot_blocks.push_back(std::move(rec));
    ++aot_stats.recorded_blocks;
}

std::vector<A32::AotBlock> A32AddressSpace::DrainRecordedAotBlocks() {
    std::vector<A32::AotBlock> out;
    out.swap(recorded_aot_blocks);
    return out;
}

CodePtr A32AddressSpace::InsertAotBlockUnlocked(const A32::AotBlockView& b) {
    if (b.location == ~u64{0} || !b.code || b.code_size < 4 || (b.code_size & 3) != 0 || b.code_size > (256u << 10)) {
        return nullptr;
    }
    const IR::LocationDescriptor loc{b.location};
    if (CodePtr existing = Get(loc)) {
        return existing;
    }
    for (u32 i = 0; i < b.reloc_count; ++i) {
        const auto& r = b.relocs[i];
        if (r.code_offset + 4 > b.code_size || (r.code_offset & 3) != 0 || r.target >= static_cast<u32>(LinkTarget::Count)) {
            return nullptr;
        }
    }
    for (u32 i = 0; i < b.link_count; ++i) {
        const auto& l = b.links[i];
        const u32 width = l.type == static_cast<u32>(BlockRelocationType::MoveToScratch1) ? 8 : 4;
        if (l.code_offset + width > b.code_size || (l.code_offset & 3) != 0 || l.type > static_cast<u32>(BlockRelocationType::MoveToScratch1)) {
            return nullptr;
        }
    }
    u32 prev_leave_off = 0;
    bool has_prev_leave = false;
    for (u32 i = 0; i < b.leaving_count; ++i) {
        const auto& lv = b.leaving[i];
        const u64 here = lv.location, start = b.location;
        const u64 pc_delta = (here & kPc) - (start & kPc);
        if (lv.code_offset + 4 > b.code_size || (lv.code_offset & 3) != 0 ||
            (has_prev_leave && lv.code_offset <= prev_leave_off) ||
            ((here ^ start) & ~(kPc | kIt)) != 0 || (here & kPc) < (start & kPc) || pc_delta >= (1u << 24)) {
            return nullptr;
        }
        prev_leave_off = lv.code_offset;
        has_prev_leave = true;
    }

    code.align(8);
    CodePtr entry_ptr = code.xptr<CodePtr>();
    std::memcpy(entry_ptr, b.code, b.code_size);
    code.set_xptr(reinterpret_cast<u32*>(entry_ptr + b.code_size));

    const u32 entry = OffsetOf(entry_ptr);
    const u32 target = targets.FindOrAdd(loc);
    ASSERT(targets[target].entry == kNone);
    targets[target].entry = entry;
    blocks.push_back({entry, target});

    for (u32 i = 0; i < b.leaving_count; ++i) {
        const auto& lv = b.leaving[i];
        const u64 here = lv.location, start = b.location;
        const u32 pc_delta = static_cast<u32>((here & kPc) - (start & kPc));
        leaving.push_back({entry + lv.code_offset, pc_delta, static_cast<u32>((here & kIt) >> 40)});
    }

    EmittedBlockInfo ebi{};
    ebi.entry_point = entry_ptr;
    ebi.size = b.code_size;
    ebi.relocations.reserve(b.reloc_count);
    for (u32 i = 0; i < b.reloc_count; ++i) {
        ebi.relocations.push_back({static_cast<std::ptrdiff_t>(b.relocs[i].code_offset), static_cast<LinkTarget>(b.relocs[i].target)});
    }
    ebi.block_relocations.reserve(b.link_count);
    for (u32 i = 0; i < b.link_count; ++i) {
        ebi.block_relocations.push_back({static_cast<std::ptrdiff_t>(b.links[i].code_offset), static_cast<BlockRelocationType>(b.links[i].type), IR::LocationDescriptor{b.links[i].target}});
    }

    Link(ebi);
    Relink(target, entry_ptr);

    const u32 guest_pc = A32::LocationDescriptor{loc}.PC();
    const u32 guest_sz = b.guest_size ? b.guest_size : 1;
    Block& blk = blocks.back();
    blk.size = guest_sz;
    longest = std::max(longest, guest_sz);
    u32& list = pages.try_emplace(guest_pc >> page_bits, kNone).first.value();
    blk.next = list;
    list = static_cast<u32>(blocks.size() - 1);

    ++aot_stats.loaded_blocks;
    aot_stats.loaded_bytes += b.code_size;
    return entry_ptr;
}

CodePtr A32AddressSpace::TryLoadAotBlock(IR::LocationDescriptor descriptor) {
    if (!conf.callbacks) {
        return nullptr;
    }
    A32::AotBlockView view{};
    if (!conf.callbacks->LookupAotBlock(descriptor.Value(), view)) {
        return nullptr;
    }
    if (view.location != descriptor.Value() || !view.code || view.code_size < 4 || (view.code_size & 3) != 0) {
        return nullptr;
    }
    if (GetRemainingSize() < view.code_size + (1u << 20)) {
        ClearCache();
    }
    UnprotectCodeMemory();
    CodePtr entry_ptr = InsertAotBlockUnlocked(view);
    if (entry_ptr) {
        mem.invalidate(reinterpret_cast<u32*>(entry_ptr), view.code_size);
    }
    ProtectCodeMemory();
    return entry_ptr;
}

std::size_t A32AddressSpace::LoadAotBlocks(const std::vector<A32::AotBlock>& in_blocks, std::size_t max_bytes) {
    if (in_blocks.empty()) {
        return 0;
    }
    UnprotectCodeMemory();
    code.align(8);
    u32* const flush_begin = code.xptr<u32*>();
    std::size_t loaded = 0;
    std::size_t bytes_loaded = 0;

    for (const auto& b : in_blocks) {
        if (bytes_loaded + b.code.size() > max_bytes || GetRemainingSize() < b.code.size() + (2u << 20)) {
            break;
        }
        A32::AotBlockView view{
            b.location,
            b.guest_size,
            b.code.data(),
            static_cast<u32>(b.code.size()),
            b.relocs.data(),
            static_cast<u32>(b.relocs.size()),
            b.links.data(),
            static_cast<u32>(b.links.size()),
            b.leaving.data(),
            static_cast<u32>(b.leaving.size()),
        };
        if (InsertAotBlockUnlocked(view)) {
            ++loaded;
            bytes_loaded += b.code.size();
        }
    }

    const size_t flush_bytes = reinterpret_cast<std::byte*>(code.xptr<u32*>()) - reinterpret_cast<std::byte*>(flush_begin);
    if (flush_bytes > 0) {
        mem.invalidate(flush_begin, flush_bytes);
    }
    ProtectCodeMemory();
    return loaded;
}

namespace {

bool TerminalIsUnemittable(const IR::Term::Terminal& term) {
    struct Visitor {
        bool operator()(const IR::Term::Interpret&) const { return true; }
        bool operator()(const IR::Term::Invalid&) const { return true; }
        bool operator()(const IR::Term::If& t) const {
            return TerminalIsUnemittable(t.then_) || TerminalIsUnemittable(t.else_);
        }
        bool operator()(const IR::Term::CheckBit& t) const {
            return TerminalIsUnemittable(t.then_) || TerminalIsUnemittable(t.else_);
        }
        bool operator()(const IR::Term::CheckHalt& t) const { return TerminalIsUnemittable(t.else_); }
        bool operator()(const IR::Term::LinkBlock&) const { return false; }
        bool operator()(const IR::Term::LinkBlockFast&) const { return false; }
        bool operator()(const IR::Term::ReturnToDispatch&) const { return false; }
        bool operator()(const IR::Term::PopRSBHint&) const { return false; }
        bool operator()(const IR::Term::FastDispatchHint&) const { return false; }
    };
    return boost::apply_visitor(Visitor{}, term);
}

void CollectTerminalTargets(const IR::Term::Terminal& term, std::vector<u64>& out) {
    struct Visitor {
        std::vector<u64>& out;
        void operator()(const IR::Term::LinkBlock& t) const { out.push_back(t.next.Value()); }
        void operator()(const IR::Term::LinkBlockFast& t) const { out.push_back(t.next.Value()); }
        void operator()(const IR::Term::If& t) const {
            CollectTerminalTargets(t.then_, out);
            CollectTerminalTargets(t.else_, out);
        }
        void operator()(const IR::Term::CheckBit& t) const {
            CollectTerminalTargets(t.then_, out);
            CollectTerminalTargets(t.else_, out);
        }
        void operator()(const IR::Term::CheckHalt& t) const { CollectTerminalTargets(t.else_, out); }
        void operator()(const IR::Term::Invalid&) const {}
        void operator()(const IR::Term::Interpret&) const {}
        void operator()(const IR::Term::ReturnToDispatch&) const {}
        void operator()(const IR::Term::PopRSBHint&) const {}
        void operator()(const IR::Term::FastDispatchHint&) const {}
    };
    boost::apply_visitor(Visitor{out}, term);
}

}  // namespace

std::vector<std::uint64_t> A32AddressSpace::PrecompileBlock(std::uint64_t location) {
    std::vector<std::uint64_t> next;
    const IR::LocationDescriptor desc{location};
    if (Get(desc) != nullptr) {
        return next;
    }

    const std::ptrdiff_t saved_offset = code.offset();
    const std::size_t saved_blocks = blocks.size();
    const std::size_t saved_recorded = recorded_aot_blocks.size();
    try {
        mcl::detail::ScopedAssertToException catch_asserts;
        IR::Block ir_block = GenerateIR(desc);
        // Skip blocks that failed to decode or end in Interpret/Invalid (e.g., privileged opcodes or inline data in .text).
        if (TerminalIsUnemittable(ir_block.GetTerminal())) {
            return next;
        }
        if (ir_block.EndLocation() == ir_block.Location()) {
            for (const auto& inst : ir_block) {
                if (inst.GetOpcode() == IR::Opcode::A32ExceptionRaised) {
                    return next;
                }
            }
        }
        if (ir_block.HasConditionFailedLocation()) {
            next.push_back(ir_block.ConditionFailedLocation().Value());
        }
        for (const auto& inst : ir_block) {
            if (inst.GetOpcode() == IR::Opcode::PushRSB && inst.GetArg(0).IsImmediate()) {
                next.push_back(inst.GetArg(0).GetU64());
            }
        }
        CollectTerminalTargets(ir_block.GetTerminal(), next);
        Emit(std::move(ir_block));
        ++emitted_blocks;
    } catch (const mcl::detail::AssertError&) {
        if (blocks.size() != saved_blocks) {
            recorded_aot_blocks.resize(saved_recorded);
            ClearCache();
        } else {
            code.set_offset(saved_offset);
        }
        ProtectCodeMemory();
        next.clear();
    }
    return next;
}

}  // namespace Dynarmic::Backend::Arm64

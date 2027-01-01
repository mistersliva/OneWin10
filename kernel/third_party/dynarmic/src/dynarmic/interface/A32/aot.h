/* Relocatable ARM64 AOT code cache records for Dynarmic A32.
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <cstdint>
#include <vector>

namespace Dynarmic::A32 {

struct AotReloc {
    std::uint32_t code_offset;
    std::uint32_t target;  // Backend::Arm64::LinkTarget
};

struct AotBlockLink {
    std::uint32_t code_offset;
    std::uint32_t type;    // Backend::Arm64::BlockRelocationType
    std::uint64_t target;  // LocationDescriptor
};

struct AotLeaving {
    std::uint32_t code_offset;
    std::uint32_t reserved;
    std::uint64_t location;  // LocationDescriptor
};

struct AotBlock {
    std::uint64_t location = 0;    // A32::LocationDescriptor::UniqueHash()
    std::uint32_t guest_size = 0;  // bytes of ARM32 guest code covered
    std::vector<std::uint8_t> code;
    std::vector<AotReloc> relocs;
    std::vector<AotBlockLink> links;
    std::vector<AotLeaving> leaving;
};

struct AotBlockView {
    std::uint64_t location = 0;
    std::uint32_t guest_size = 0;
    const std::uint8_t* code = nullptr;
    std::uint32_t code_size = 0;
    const AotReloc* relocs = nullptr;
    std::uint32_t reloc_count = 0;
    const AotBlockLink* links = nullptr;
    std::uint32_t link_count = 0;
    const AotLeaving* leaving = nullptr;
    std::uint32_t leaving_count = 0;
};

struct AotStats {
    std::uint64_t loaded_blocks = 0;
    std::uint64_t loaded_bytes = 0;
    std::uint64_t recorded_blocks = 0;
};

}  // namespace Dynarmic::A32

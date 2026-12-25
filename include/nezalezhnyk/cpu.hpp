#pragma once

#include <cstdint>
#include <vector>
#include "nezalezhnyk/isa.hpp"
#include "nezalezhnyk/register_file.hpp"
#include "nezalezhnyk/memory.hpp"

namespace nzk {

// 5-стадійний конвеєр (ADR 006): IF -> ID -> EX -> MEM -> WB.
// Forwarding покриває EX/MEM->EX і MEM/WB->EX; load-use hazard
// обробляється одним тактом stall; control hazard — predict-not-taken + flush.
class Cpu {
public:
    explicit Cpu(Memory& mem, uint64_t startPc = 0);

    void loadProgram(const std::vector<uint32_t>& program, uint64_t startAddr = 0);

    // Один такт конвеєра.
    void tick();

    // Просуває конвеєр, доки не завершиться (WB) рівно одна інструкція.
    void step();

    void run(uint64_t maxInstructions = 100000);

    bool halted() const { return halted_; }
    bool breakpointHit() const { return breakpointHit_; }
    uint64_t pc() const { return pc_; }
    uint64_t instructionsExecuted() const { return instructionsExecuted_; }
    uint64_t cyclesExecuted() const { return cycles_; }

    RegisterFile& registers() { return regs_; }
    const RegisterFile& registers() const { return regs_; }

private:
    struct IfIdReg  { bool valid = false; uint32_t raw = 0; uint64_t pc = 0; };
    struct IdExReg  { bool valid = false; Instruction ins{}; uint64_t pc = 0; uint64_t rs1Val = 0; uint64_t rs2Val = 0; };
    struct ExMemReg { bool valid = false; Instruction ins{}; uint64_t aluResult = 0; uint64_t storeValue = 0; };
    struct MemWbReg { bool valid = false; Instruction ins{}; uint64_t result = 0; };

    bool pipelineEmpty() const {
        return !ifId_.valid && !idEx_.valid && !exMem_.valid && !memWb_.valid;
    }

    RegisterFile regs_;
    Memory& mem_;
    uint64_t pc_;
    bool halted_ = false;
    bool breakpointHit_ = false;
    uint64_t instructionsExecuted_ = 0;
    uint64_t cycles_ = 0;

    IfIdReg  ifId_;
    IdExReg  idEx_;
    ExMemReg exMem_;
    MemWbReg memWb_;
};

} // namespace nzk
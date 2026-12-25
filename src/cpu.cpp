#include "nezalezhnyk/cpu.hpp"
#include "nezalezhnyk/alu.hpp"

namespace nzk {

namespace {

bool isBranch(Mnemonic m) {
    switch (m) {
        case Mnemonic::BEQ: case Mnemonic::BNE: case Mnemonic::BLT:
        case Mnemonic::BGE: case Mnemonic::BLTU: case Mnemonic::BGEU:
            return true;
        default:
            return false;
    }
}

bool evaluateBranch(Mnemonic m, uint64_t a, uint64_t b) {
    switch (m) {
        case Mnemonic::BEQ:  return a == b;
        case Mnemonic::BNE:  return a != b;
        case Mnemonic::BLT:  return static_cast<int64_t>(a) < static_cast<int64_t>(b);
        case Mnemonic::BGE:  return static_cast<int64_t>(a) >= static_cast<int64_t>(b);
        case Mnemonic::BLTU: return a < b;
        case Mnemonic::BGEU: return a >= b;
        default:              return false;
    }
}

// Чи пише інструкція результат у rd — потрібно і для WB, і для forwarding.
bool writesRd(Mnemonic m) {
    if (aluOpFor(m) != AluOp::UNSUPPORTED) return true;
    switch (m) {
        case Mnemonic::LUI_:
        case Mnemonic::LB: case Mnemonic::LH: case Mnemonic::LW: case Mnemonic::LD:
        case Mnemonic::LBU: case Mnemonic::LHU: case Mnemonic::LWU:
        case Mnemonic::JAL_: case Mnemonic::JALR_:
            return true;
        default:
            return false;
    }
}

} // anonymous namespace

Cpu::Cpu(Memory& mem, uint64_t startPc) : mem_(mem), pc_(startPc) {}

void Cpu::loadProgram(const std::vector<uint32_t>& program, uint64_t startAddr) {
    uint64_t addr = startAddr;
    for (uint32_t word : program) {
        mem_.storeWord(addr, word);
        addr += 4;
    }
    pc_ = startAddr;
    halted_ = false;
    breakpointHit_ = false;
    instructionsExecuted_ = 0;
    cycles_ = 0;
    ifId_ = IfIdReg{};
    idEx_ = IdExReg{};
    exMem_ = ExMemReg{};
    memWb_ = MemWbReg{};
}

void Cpu::tick() {
    if (halted_ && pipelineEmpty()) {
        return; // конвеєр спорожнів після зупинки — робити нічого
    }

    // --- 1. WB: записуємо в регістровий файл результат минулого такту ---
    MemWbReg oldMemWb = memWb_;
    if (oldMemWb.valid) {
        if (writesRd(oldMemWb.ins.mnemonic)) {
            regs_.write(oldMemWb.ins.rd, oldMemWb.result);
        }
        ++instructionsExecuted_;
        if (oldMemWb.ins.mnemonic == Mnemonic::EBREAK) {
            breakpointHit_ = true;
        }
    }

    // --- 2. MEM: використовує стан EX/MEM з минулого такту ---
    ExMemReg oldExMem = exMem_;
    MemWbReg newMemWb{};
    if (oldExMem.valid) {
        newMemWb.valid = true;
        newMemWb.ins = oldExMem.ins;
        newMemWb.pc = oldExMem.pc;
        if (isLoad(oldExMem.ins.mnemonic)) {
            newMemWb.result = mem_.load(oldExMem.ins.mnemonic, oldExMem.aluResult);
        } else if (isStore(oldExMem.ins.mnemonic)) {
            mem_.store(oldExMem.ins.mnemonic, oldExMem.aluResult, oldExMem.storeValue);
        } else {
            newMemWb.result = oldExMem.aluResult;
        }
    }

    // --- 3. EX: використовує стан ID/EX з минулого такту; forwarding
    //          зі (старих) EX/MEM і MEM/WB — саме тих значень, які ще не
    //          перезаписані на цьому такті ---
    IdExReg oldIdEx = idEx_;
    ExMemReg newExMem{};
    bool branchFlush = false;
    uint64_t branchTarget = 0;
    bool willHaltAfterThis = false;

    if (oldIdEx.valid) {
        const Instruction& ins = oldIdEx.ins;

        auto forward = [&](uint8_t reg, uint64_t decoded) -> uint64_t {
            if (reg == 0) return 0;
            if (oldExMem.valid && writesRd(oldExMem.ins.mnemonic) && oldExMem.ins.rd == reg) {
                return oldExMem.aluResult; // EX/MEM -> EX
            }
            if (oldMemWb.valid && writesRd(oldMemWb.ins.mnemonic) && oldMemWb.ins.rd == reg) {
                return oldMemWb.result; // MEM/WB -> EX
            }
            return decoded;
        };

        bool usesRs2AsRegister = (ins.format == Format::R) || isBranch(ins.mnemonic) || isStore(ins.mnemonic);
        uint64_t a = forward(ins.rs1, oldIdEx.rs1Val);
        uint64_t b = usesRs2AsRegister ? forward(ins.rs2, oldIdEx.rs2Val)
                                        : static_cast<uint64_t>(ins.imm);

        newExMem.valid = true;
        newExMem.ins = ins;
        newExMem.pc = oldIdEx.pc;

        AluOp op = aluOpFor(ins.mnemonic);
        if (op != AluOp::UNSUPPORTED) {
            newExMem.aluResult = executeAlu(op, a, b);
        } else if (ins.mnemonic == Mnemonic::LUI_) {
            newExMem.aluResult = static_cast<uint64_t>(ins.imm);
        } else if (isLoad(ins.mnemonic) || isStore(ins.mnemonic)) {
            newExMem.aluResult = a + static_cast<uint64_t>(ins.imm); // адреса
            if (isStore(ins.mnemonic)) {
                newExMem.storeValue = forward(ins.rs2, oldIdEx.rs2Val);
            }
        } else if (isBranch(ins.mnemonic)) {
            uint64_t rs2Val = forward(ins.rs2, oldIdEx.rs2Val);
            if (evaluateBranch(ins.mnemonic, a, rs2Val)) {
                branchFlush = true;
                branchTarget = oldIdEx.pc + static_cast<uint64_t>(ins.imm);
            }
        } else if (ins.mnemonic == Mnemonic::JAL_) {
            newExMem.aluResult = oldIdEx.pc + 4;
            branchFlush = true;
            branchTarget = oldIdEx.pc + static_cast<uint64_t>(ins.imm);
        } else if (ins.mnemonic == Mnemonic::JALR_) {
            newExMem.aluResult = oldIdEx.pc + 4;
            branchFlush = true;
            branchTarget = (a + static_cast<uint64_t>(ins.imm)) & ~uint64_t{1};
        } else if (ins.mnemonic == Mnemonic::ECALL || ins.mnemonic == Mnemonic::EBREAK) {
            willHaltAfterThis = true; // припиняємо вибірку нових інструкцій;
                                       // сама зупинка/breakpoint фіксується у WB
        }
    }

    // --- 4. ID: декодуємо інструкцію, вибрану минулого такту; регістровий
    //          файл читаємо ПІСЛЯ запису WB цього ж такту (крок 1) —
    //          "запис у першій половині такту, читання у другій" ---
    IfIdReg oldIfId = ifId_;
    IdExReg newIdEx{};
    if (oldIfId.valid) {
        Instruction ins = decode(oldIfId.raw);
        newIdEx.valid = true;
        newIdEx.ins = ins;
        newIdEx.pc = oldIfId.pc;
        newIdEx.rs1Val = regs_.read(ins.rs1);
        newIdEx.rs2Val = regs_.read(ins.rs2);
    }

    // --- Load-use hazard: інструкція, що щойно ввійшла в ID, одразу читає
    //     регістр, який досі в EX (oldIdEx) і є результатом load —
    //     forward нема звідки взяти (дані з'являться лише після MEM) ---
    bool loadUseStall = oldIdEx.valid && isLoad(oldIdEx.ins.mnemonic) && newIdEx.valid &&
        ((newIdEx.ins.rs1 != 0 && newIdEx.ins.rs1 == oldIdEx.ins.rd) ||
         (newIdEx.ins.rs2 != 0 && newIdEx.ins.rs2 == oldIdEx.ins.rd &&
          (newIdEx.ins.format == Format::R || isBranch(newIdEx.ins.mnemonic) || isStore(newIdEx.ins.mnemonic))));

    // --- 5. IF: вибираємо нову інструкцію, якщо немає stall ---
    IfIdReg newIfId{};
    if (loadUseStall) {
        newIfId = oldIfId;   // затримуємо ту саму інструкцію в IF/ID ще на такт
        newIdEx = IdExReg{}; // bubble замість неї в ID/EX
    } else if (!halted_ && (pc_ + 4 <= mem_.size() || (!oldIfId.valid && !oldIdEx.valid))) {
        // Вибірка наперед за межі пам'яті не є помилкою, поки старша
        // інструкція (в ID або EX) ще може зупинити CPU чи змінити pc
        newIfId.valid = true;
        newIfId.raw = mem_.fetchWord(pc_);
        newIfId.pc = pc_;
        pc_ += 4;
    }

    // --- Control hazard: перехід спрацював на стадії EX — скидаємо дві молодші стадії ---
    if (branchFlush) {
        newIfId = IfIdReg{};
        newIdEx = IdExReg{};
        pc_ = branchTarget;
    }

    if (willHaltAfterThis) {
        halted_ = true;
        newIfId = IfIdReg{};
        newIdEx = IdExReg{};
        pc_ = oldIdEx.pc + 4;
    }

    ifId_ = newIfId;
    idEx_ = newIdEx;
    exMem_ = newExMem;
    memWb_ = newMemWb;

    ++cycles_;
}

void Cpu::step() {
    if (halted_ && pipelineEmpty()) return;
    uint64_t target = instructionsExecuted_ + 1;
    while (instructionsExecuted_ < target && (!halted_ || !pipelineEmpty())) {
        tick();
    }
}

void Cpu::run(uint64_t maxInstructions) {
    uint64_t startCount = instructionsExecuted_;
    while (instructionsExecuted_ - startCount < maxInstructions && (!halted_ || !pipelineEmpty())) {
        tick();
    }
}

} // namespace nzk

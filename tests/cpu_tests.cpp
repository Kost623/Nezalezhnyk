#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "nezalezhnyk/cpu.hpp"
#include "nezalezhnyk/encoder.hpp"

namespace {

int failures = 0;

void check(const std::string& name, uint64_t actual, uint64_t expected) {
    if (actual != expected) {
        std::cout << "[FAIL] " << name << ": отримано " << actual
                   << ", очікувалось " << expected << '\n';
        ++failures;
    } else {
        std::cout << "[ OK ] " << name << '\n';
    }
}

void checkBool(const std::string& name, bool actual, bool expected) {
    check(name, actual ? 1 : 0, expected ? 1 : 0);
}

// Короткі обгортки над енкодером для тестів конвеєра.
namespace op = nzk::opcode;
namespace enc = nzk::encode;

uint32_t addi(int rd, int rs1, int imm) { return enc::iType(op::ALU_I, rd, 0b000, rs1, imm); }
uint32_t add(int rd, int rs1, int rs2)  { return enc::rType(op::ALU_R, rd, 0b000, rs1, rs2, 0); }
uint32_t sub(int rd, int rs1, int rs2)  { return enc::rType(op::ALU_R, rd, 0b000, rs1, rs2, 0b0100000); }
uint32_t ld(int rd, int rs1, int imm)   { return enc::iType(op::LOAD, rd, 0b011, rs1, imm); }
uint32_t sd(int rs2, int rs1, int imm)  { return enc::sType(op::STORE, 0b011, rs1, rs2, imm); }
uint32_t beq(int rs1, int rs2, int imm) { return enc::bType(op::BRANCH, 0b000, rs1, rs2, imm); }
uint32_t bne(int rs1, int rs2, int imm) { return enc::bType(op::BRANCH, 0b001, rs1, rs2, imm); }
uint32_t jalr(int rd, int rs1, int imm) { return enc::iType(op::JALR, rd, 0b000, rs1, imm); }
uint32_t ecall()                        { return enc::iType(op::SYSTEM, 0, 0, 0, 0); }

// Виконує програму; значення за адресою 128 задається заздалегідь.
struct Run {
    nzk::Memory mem{256};
    nzk::Cpu cpu{mem};

    explicit Run(const std::vector<uint32_t>& program, uint64_t data = 0) {
        cpu.loadProgram(program);
        mem.store(nzk::Mnemonic::SD, 128, data);
        cpu.run(1000);
    }
    uint64_t reg(int r) const { return cpu.registers().read(r); }
};

} // namespace

int main() {
    using namespace nzk;

    // 1. BEQ: перехід НЕ відбувається, коли регістри різні.
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::iType(opcode::ALU_I, 1, 0b000, 0, 1),  // addi x1, x0, 1
            encode::iType(opcode::ALU_I, 2, 0b000, 0, 2),  // addi x2, x0, 2
            encode::bType(opcode::BRANCH, 0b000, 1, 2, 100), // beq x1, x2, +100 (не спрацює)
            encode::iType(opcode::ALU_I, 3, 0b000, 0, 77), // addi x3, x0, 77 (має виконатись)
            encode::iType(opcode::SYSTEM, 0, 0, 0, 0),     // ecall
        };
        cpu.loadProgram(program);
        cpu.run();
        check("BEQ не спрацьовує при x1 != x2", cpu.registers().read(3), 77);
    }

    // 2. BEQ: перехід ВІДБУВАЄТЬСЯ, коли регістри рівні.
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::iType(opcode::ALU_I, 1, 0b000, 0, 5),   //  0: addi x1, x0, 5
            encode::iType(opcode::ALU_I, 2, 0b000, 0, 5),   //  4: addi x2, x0, 5
            encode::bType(opcode::BRANCH, 0b000, 1, 2, 8),   //  8: beq x1, x2, +8 -> ціль 16
            encode::iType(opcode::ALU_I, 3, 0b000, 0, 999),  // 12: addi x3, x0, 999 (має бути ПРОПУЩЕНО)
            encode::iType(opcode::SYSTEM, 0, 0, 0, 0),       // 16: ecall
        };
        cpu.loadProgram(program);
        cpu.run();
        check("BEQ спрацьовує при x1 == x2, x3 лишається 0", cpu.registers().read(3), 0);
    }

    // 3. JAL зберігає адресу повернення (pc+4) у rd.
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::jType(opcode::JAL, 5, 8),               // 0: jal x5, +8 -> ціль 8
            encode::iType(opcode::ALU_I, 6, 0b000, 0, 999),  // 4: (пропущено)
            encode::iType(opcode::SYSTEM, 0, 0, 0, 0),       // 8: ecall
        };
        cpu.loadProgram(program);
        cpu.run();
        check("JAL: x5 == pc+4 == 4", cpu.registers().read(5), 4);
        check("JAL: адреса 4 пропущена, x6 лишається 0", cpu.registers().read(6), 0);
    }

    // 4. JALR з rd=x0 не змінює x0 (жорстко зашитий нуль).
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::iType(opcode::ALU_I, 1, 0b000, 0, 8),    //  0: addi x1, x0, 8 (адреса переходу)
            encode::iType(opcode::JALR, 0, 0b000, 1, 0),      //  4: jalr x0, x1, 0 -> jump to 8
            encode::iType(opcode::ALU_I, 2, 0b000, 0, 555),   //  8: addi x2, x0, 555 (ціль jalr — виконується)
            encode::iType(opcode::SYSTEM, 0, 0, 0, 0),        // 12: ecall
        };
        cpu.loadProgram(program);
        cpu.run();
        checkBool("JALR: x0 лишається 0 навіть при rd=x0", cpu.registers().read(0) == 0, true);
        check("JALR: перехід приземлився на адресу 8, x2 виконався", cpu.registers().read(2), 555);
        check("pc після ecall на адресі 12", cpu.pc(), 16); // ecall не змінює nextPc, лише зупиняє подальші step()
    }

    // 5. ECALL зупиняє виконання (halted() == true), run() не заходить далі.
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::iType(opcode::SYSTEM, 0, 0, 0, 0),        // 0: ecall
            encode::iType(opcode::ALU_I, 1, 0b000, 0, 999),   // 4: (НЕ має виконатись)
        };
        cpu.loadProgram(program);
        cpu.run();
        checkBool("ECALL встановлює halted()", cpu.halted(), true);
        check("ECALL: інструкція після ecall не виконується", cpu.registers().read(1), 0);
        check("Виконано рівно 1 інструкцію", cpu.instructionsExecuted(), 1);
    }

    // 6. EBREAK зупиняє виконання й окремо позначається як breakpointHit().
    {
        Memory mem(256);
        Cpu cpu(mem);
        std::vector<uint32_t> program = {
            encode::iType(opcode::SYSTEM, 0, 0, 0, 1),        // 0: ebreak (imm=1 відрізняє від ecall)
        };
        cpu.loadProgram(program);
        cpu.run();
        checkBool("EBREAK встановлює halted()", cpu.halted(), true);
        checkBool("EBREAK встановлює breakpointHit()", cpu.breakpointHit(), true);
    }

    // 7. Forwarding EX/MEM -> EX: результат потрібен одразу наступній інструкції.
    {
        Run r({addi(1, 0, 5), add(2, 1, 1), ecall()});
        check("Forwarding EX/MEM: x2 == 10", r.reg(2), 10);
    }

    // 8. Forwarding MEM/WB -> EX: між інструкціями є ще одна.
    {
        Run r({addi(1, 0, 5), addi(9, 0, 1), sub(2, 1, 9), ecall()});
        check("Forwarding MEM/WB: x2 == 4", r.reg(2), 4);
    }

    // 9. Два записи в один регістр: перемагає новіший (EX/MEM).
    {
        Run r({addi(1, 0, 1), addi(1, 0, 2), add(2, 1, 0), ecall()});
        check("Forwarding бере новіше значення", r.reg(2), 2);
    }

    // 10. x0 не форвардиться, навіть якщо попередня інструкція "пише" в нього.
    {
        Run r({addi(0, 0, 7), add(2, 0, 0), ecall()});
        check("x0 не форвардиться", r.reg(2), 0);
    }

    // 11. Load-use по rs1 та rs2.
    {
        Run a({ld(1, 0, 128), addi(2, 1, 1), ecall()}, 41);
        check("Load-use по rs1", a.reg(2), 42);
        Run b({ld(1, 0, 128), add(2, 0, 1), ecall()}, 41);
        check("Load-use по rs2", b.reg(2), 41);
    }

    // 12. Load-use коштує рівно один такт stall.
    {
        Run dependent({ld(1, 0, 128), add(2, 1, 1), ecall()});
        Run independent({ld(1, 0, 128), add(2, 0, 0), ecall()});
        check("Stall == 1 такт", dependent.cpu.cyclesExecuted(),
              independent.cpu.cyclesExecuted() + 1);
    }

    // 13. Store отримує дані та адресу через forwarding / після load.
    {
        Run a({addi(1, 0, 9), sd(1, 0, 128), ecall()});
        check("Forwarding даних у store", a.mem.load(Mnemonic::LD, 128), 9);
        Run b({addi(3, 0, 128), sd(3, 3, 8), ecall()});
        check("Forwarding адреси у store", b.mem.load(Mnemonic::LD, 136), 128);
        Run c({ld(1, 0, 128), sd(1, 0, 136), ecall()}, 77);
        check("Load одразу перед store", c.mem.load(Mnemonic::LD, 136), 77);
    }

    // 14. Branch і JALR бачать щойно обчислені значення.
    {
        Run a({addi(1, 0, 3), beq(1, 0, 8), addi(2, 0, 1), ecall()});
        check("Branch порівнює свіже x1 (не перехід)", a.reg(2), 1);
        Run b({addi(1, 0, 12), jalr(5, 1, 0), addi(2, 0, 999), ecall()});
        check("JALR бере свіжу адресу", b.reg(2), 0);
    }

    // 15. Взятий перехід скидає store з неправильної гілки.
    {
        Run r({beq(0, 0, 12), sd(0, 0, 128), addi(2, 0, 999), ecall()}, 55);
        check("Flush: store не виконався", r.mem.load(Mnemonic::LD, 128), 55);
        check("Flush: x2 лишається 0", r.reg(2), 0);
    }

    // 16. Цикл із переходом назад: 3 + 2 + 1.
    {
        Run r({addi(1, 0, 3), add(2, 2, 1), addi(1, 1, -1), bne(1, 0, -8), ecall()});
        check("Цикл: x2 == 6", r.reg(2), 6);
    }

    // 17. ECALL не скасовує старші інструкції.
    {
        Run r({addi(1, 0, 1), addi(2, 0, 2), ecall()});
        check("Перед ecall: x1 записано", r.reg(1), 1);
        check("Перед ecall: x2 записано", r.reg(2), 2);
    }

    // 18. ECALL в останньому слові пам'яті: вибірка наперед не має падати.
    {
        Memory mem(8);
        Cpu cpu(mem);
        cpu.loadProgram({addi(1, 0, 1), ecall()});
        bool threw = false;
        try {
            cpu.run(1000);
        } catch (const std::out_of_range&) {
            threw = true;
        }
        checkBool("ECALL в кінці пам'яті без винятку", threw, false);
        check("ECALL в кінці пам'яті: x1 == 1", cpu.registers().read(1), 1);
    }

    std::cout << '\n';
    if (failures == 0) {
        std::cout << "Усі тести пройдені успішно.\n";
    } else {
        std::cout << failures << " тест(и) провалено.\n";
    }
    return failures == 0 ? 0 : 1;
}

#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

#include "nezalezhnyk/encoder.hpp"
#include "nezalezhnyk/isa.hpp"

// Перша тестова програма для Nezalezhnyk CPU:
//   x1 = 5; x2 = 10; x3 = x1 + x2 (= 15);
//   mem[1024] = x3; x4 = mem[1024] (= 15); ebreak
int main() {
    using namespace nzk;

    std::vector<uint32_t> program;

    // ADDI x1, x0, 5
    program.push_back(encode::iType(opcode::ALU_I, /*rd=*/1, /*funct3=*/0b000, /*rs1=*/0, /*imm=*/5));
    // ADDI x2, x0, 10
    program.push_back(encode::iType(opcode::ALU_I, 2, 0b000, 0, 10));
    // ADD x3, x1, x2
    program.push_back(encode::rType(opcode::ALU_R, /*rd=*/3, /*funct3=*/0b000, /*rs1=*/1, /*rs2=*/2, /*funct7=*/0b0000000));
    // SW x3, 1024(x0)
    program.push_back(encode::sType(opcode::STORE, /*funct3=*/0b010, /*rs1=*/0, /*rs2=*/3, /*imm=*/1024));
    // LW x4, 1024(x0)
    program.push_back(encode::iType(opcode::LOAD, /*rd=*/4, /*funct3=*/0b010, /*rs1=*/0, /*imm=*/1024));
    // EBREAK (imm=1 у SYSTEM-полі; imm=0 було б ECALL)
    program.push_back(encode::iType(opcode::SYSTEM, 0, 0, 0, /*imm=*/1));

    const char* outPath = "first_test.bin";
    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
        std::cerr << "Не вдалося створити " << outPath << "\n";
        return 1;
    }

    for (uint32_t word : program) {
        // little-endian, як очікує Memory
        unsigned char bytes[4] = {
            static_cast<unsigned char>(word & 0xFF),
            static_cast<unsigned char>((word >> 8) & 0xFF),
            static_cast<unsigned char>((word >> 16) & 0xFF),
            static_cast<unsigned char>((word >> 24) & 0xFF),
        };
        out.write(reinterpret_cast<const char*>(bytes), 4);
    }

    std::cout << "Записано " << program.size() << " інструкцій у " << outPath << "\n";
    return 0;
}
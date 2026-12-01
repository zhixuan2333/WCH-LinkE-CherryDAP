#ifndef IRQ_H
#define IRQ_H

/*
 * Interrupt handler attribute.
 *
 * WCH's own GCC (MounRiver toolchain) understands
 * __attribute__((interrupt("WCH-Interrupt-fast"))), which relies on the
 * QingKe hardware prologue/epilogue (HPE). Upstream GCC (xPack
 * riscv-none-elf-gcc) silently ignores that argument and emits a normal
 * function ending in "ret" instead of "mret", which crashes on the first
 * interrupt. The standard "machine" interrupt attribute works on every
 * toolchain: registers are saved in software (redundant but harmless with
 * HPE enabled) and the handler returns with mret.
 */
#define IRQ_HANDLER __attribute__((interrupt("machine")))

#endif

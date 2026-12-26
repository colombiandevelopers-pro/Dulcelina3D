/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_script.h - VM de bytecode pequena y determinista (F5).
 *
 * Pensada para condiciones de dialogo, triggers y eventos de mundo. Sin
 * malloc: el codigo es un buffer propiedad del juego y la VM guarda pila,
 * memoria de datos y eventos en tamano fijo. Cada ejecucion tiene un limite
 * de pasos para que un script no pueda colgar el juego.
 *
 * Los saltos son relativos al byte siguiente al operando, en s16.
 */
#ifndef MW_SCRIPT_H
#define MW_SCRIPT_H

#include "mw_types.h"

#define MW_SCRIPT_DATA_SIZE   256
#define MW_SCRIPT_STACK_SIZE  32
#define MW_SCRIPT_EVENTS      16

/* Opcodes. Los operandos multibyte son little-endian. */
enum {
    MW_OP_HALT = 0,
    MW_OP_PUSH8,     /* imm8                         */
    MW_OP_PUSH16,    /* imm16                        */
    MW_OP_LOAD8,     /* addr8 -> push data[addr]     */
    MW_OP_STORE8,    /* addr8 <- pop                 */
    MW_OP_DUP,
    MW_OP_DROP,
    MW_OP_SWAP,
    MW_OP_ADD,
    MW_OP_SUB,
    MW_OP_MUL,
    MW_OP_AND,
    MW_OP_OR,
    MW_OP_XOR,
    MW_OP_EQ,        /* a b -> (a == b)              */
    MW_OP_LT,        /* a b -> (a < b)               */
    MW_OP_GT,        /* a b -> (a > b)               */
    MW_OP_JMP,       /* rel16                        */
    MW_OP_JZ,        /* rel16 si tope == 0           */
    MW_OP_JNZ,       /* rel16 si tope != 0           */
    MW_OP_EMIT,      /* event8: registra un evento   */
    MW_OP_NOP
};

typedef struct {
    const u8 *code;
    u32 code_size;

    s32 stack[MW_SCRIPT_STACK_SIZE];
    int sp;

    u8 data[MW_SCRIPT_DATA_SIZE];

    u8 events[MW_SCRIPT_EVENTS];
    u32 event_count;

    u32 pc;
    u32 steps;
    u8 halted;
    u8 error;
} mw_script;

void mw_script_init(mw_script *s);

/* Copia la referencia al codigo (no lo copia). Devuelve 0 si es invalido. */
int mw_script_load(mw_script *s, const u8 *code, u32 size);

/* Ejecuta hasta max_steps. Devuelve 1 si termina con HALT sin error. */
int mw_script_run(mw_script *s, u32 max_steps);

#endif /* MW_SCRIPT_H */

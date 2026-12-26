/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_script.c - Interpretador de bytecode con pila, datos y eventos.
 */
#include "mw_script.h"

#include <string.h>

void mw_script_init(mw_script *s)
{
    if (!s)
        return;
    memset(s, 0, sizeof(*s));
}

int mw_script_load(mw_script *s, const u8 *code, u32 size)
{
    if (!s || !code || size == 0)
        return 0;
    mw_script_init(s);
    s->code = code;
    s->code_size = size;
    return 1;
}

static int push(mw_script *s, s32 v)
{
    if (s->sp >= MW_SCRIPT_STACK_SIZE)
        return 0;
    s->stack[s->sp++] = v;
    return 1;
}

static int pop(mw_script *s, s32 *v)
{
    if (s->sp <= 0)
        return 0;
    *v = s->stack[--s->sp];
    return 1;
}

static int read_u16(const mw_script *s, u32 at, u32 *v)
{
    if (at + 1 >= s->code_size)
        return 0;
    *v = (u32)s->code[at] | ((u32)s->code[at + 1] << 8);
    return 1;
}

int mw_script_run(mw_script *s, u32 max_steps)
{
    if (!s || !s->code)
        return 0;

    while (!s->halted && !s->error) {
        u8 op;

        if (s->steps >= max_steps) {
            s->error = 1;
            break;
        }
        if (s->pc >= s->code_size) {
            s->error = 1;
            break;
        }

        op = s->code[s->pc++];
        s->steps++;

        switch (op) {
        case MW_OP_HALT:
            s->halted = 1;
            break;

        case MW_OP_PUSH8:
            if (s->pc >= s->code_size ||
                !push(s, (s32)s->code[s->pc++]))
                s->error = 1;
            break;

        case MW_OP_PUSH16: {
            u32 v;
            if (!read_u16(s, s->pc, &v) || !push(s, (s32)v))
                s->error = 1;
            else
                s->pc += 2;
            break;
        }

        case MW_OP_LOAD8:
            if (s->pc >= s->code_size ||
                !push(s, (s32)s->data[s->code[s->pc++]]))
                s->error = 1;
            break;

        case MW_OP_STORE8: {
            s32 v;
            if (s->pc >= s->code_size || !pop(s, &v))
                s->error = 1;
            else
                s->data[s->code[s->pc++]] = (u8)v;
            break;
        }

        case MW_OP_DUP:
            if (s->sp <= 0 || !push(s, s->stack[s->sp - 1]))
                s->error = 1;
            break;

        case MW_OP_DROP: {
            s32 v;
            if (!pop(s, &v))
                s->error = 1;
            break;
        }

        case MW_OP_SWAP:
            if (s->sp < 2)
                s->error = 1;
            else {
                s32 t = s->stack[s->sp - 1];
                s->stack[s->sp - 1] = s->stack[s->sp - 2];
                s->stack[s->sp - 2] = t;
            }
            break;

        case MW_OP_ADD:
        case MW_OP_SUB:
        case MW_OP_MUL:
        case MW_OP_AND:
        case MW_OP_OR:
        case MW_OP_XOR:
        case MW_OP_EQ:
        case MW_OP_LT:
        case MW_OP_GT: {
            s32 a, b;
            if (!pop(s, &b) || !pop(s, &a)) {
                s->error = 1;
                break;
            }
            switch (op) {
            case MW_OP_ADD: a = a + b; break;
            case MW_OP_SUB: a = a - b; break;
            case MW_OP_MUL: a = a * b; break;
            case MW_OP_AND: a = a & b; break;
            case MW_OP_OR:  a = a | b; break;
            case MW_OP_XOR: a = a ^ b; break;
            case MW_OP_EQ:  a = (a == b); break;
            case MW_OP_LT:  a = (a < b); break;
            default:        a = (a > b); break;
            }
            if (!push(s, a))
                s->error = 1;
            break;
        }

        case MW_OP_JMP:
        case MW_OP_JZ:
        case MW_OP_JNZ: {
            u32 rel;
            int take = 1;

            if (!read_u16(s, s->pc, &rel)) {
                s->error = 1;
                break;
            }
            if (op != MW_OP_JMP) {
                s32 v;
                if (!pop(s, &v)) {
                    s->error = 1;
                    break;
                }
                take = (op == MW_OP_JZ) ? (v == 0) : (v != 0);
            }
            if (take) {
                s32 target = (s32)s->pc + 2 + (s16)rel;
                if (target < 0 || (u32)target >= s->code_size) {
                    s->error = 1;
                    break;
                }
                s->pc = (u32)target;
            } else {
                s->pc += 2;
            }
            break;
        }

        case MW_OP_EMIT:
            if (s->pc >= s->code_size ||
                s->event_count >= MW_SCRIPT_EVENTS) {
                s->error = 1;
            } else {
                s->events[s->event_count++] = s->code[s->pc++];
            }
            break;

        case MW_OP_NOP:
            break;

        default:
            s->error = 1;
            break;
        }
    }

    return (s->halted && !s->error) ? 1 : 0;
}

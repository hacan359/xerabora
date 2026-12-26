/* Builds the watch list from the loaded set: direct entries, pointer
   chain nodes and operation nodes, for a PS2 or a PS1. */
#include "watchlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "protocol.h"

/* Internal rcheevos headers: the memref pool of the loaded game is the
   only place that knows which addresses the achievement set reads, and
   rcheevos has no public accessor for it. */
#include "rc_client_internal.h"
#include "rc_consoles.h"
#include "rc_internal.h"
#include "rc_runtime_types.h"

/* The entries, address and size apart; watchlist_serialize() packs
   them. */
static uint32_t g_addr[RA_WATCH_MAX];
static uint8_t g_size[RA_WATCH_MAX];
static unsigned int g_offset[RA_WATCH_MAX]; /* byte offset of each value in a snapshot */

/* 1 when the console computes operation nodes: a PS2 whose "RAQ1" has
   the ops field set. */
static int g_ops = 0;
static int g_count = 0;
static int g_bytes = 0;

static unsigned char g_values[RA_SNAP_MAX_BYTES];
static int g_have_values = 0;
static int g_have_nodes = 0;

/* The memref behind each entry, so a pointer chain can name its parent
   by index instead of matching addresses a second time. */
static const rc_memref_t *g_direct_of[RA_WATCH_MAX];

/* Pointer chains for the console, parents always before their children.
   g_node_of[i] is the memref node i serves. */
static struct ra_node g_nodes[RA_NODE_MAX];
static const rc_memref_t *g_node_of[RA_NODE_MAX];
static int g_node_count = 0;
static int g_node_full = 0;
static int g_node_cap = RA_NODE_MAX;
static int g_ps2_level = PS2_LEVEL_OPS; /* what the console can do: see watchlist.h */
static int g_with_recall = 0;

/* Snapshot values are little-endian on the wire, whatever this PC is. */
static unsigned int load_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

/* Bytes the console must read for a memref of this size. Matches what
   the console derives from the packed list entry. */
static int memsize_bytes(uint8_t size)
{
    switch (size) {
        case RC_MEMSIZE_8_BITS:
        case RC_MEMSIZE_BIT_0:
        case RC_MEMSIZE_BIT_1:
        case RC_MEMSIZE_BIT_2:
        case RC_MEMSIZE_BIT_3:
        case RC_MEMSIZE_BIT_4:
        case RC_MEMSIZE_BIT_5:
        case RC_MEMSIZE_BIT_6:
        case RC_MEMSIZE_BIT_7:
        case RC_MEMSIZE_LOW:
        case RC_MEMSIZE_HIGH:
        case RC_MEMSIZE_BITCOUNT:
            return 1;
        case RC_MEMSIZE_16_BITS:
        case RC_MEMSIZE_16_BITS_BE:
            return 2;
        default:
            return 4;
    }
}

/* Chains the console resolves are not counted here. What is left are
   the ones that cannot be compiled into a node: a chain whose offset is
   not a constant, one that hangs off a delta or prior value the console
   keeps no history for, or one over the node or snapshot ceiling. Such
   achievements are NOT disabled. The rcheevos maintainers' guidance (RA
   forum, 28.08.2026): the runtime follows pointers whatever they hold
   and expects a failed read to return 0; since nearly all logic watches
   values change, a permanent 0 does not trigger anything, it just never
   fires. Disabling them would only hide that from the user. So they
   stay active, and their number is reported as "unsupported". */
static int g_indirect = 0;
/* The achievements that cannot unlock, and why, from the last build. */
static unsigned g_bad_id[WATCH_BAD_MAX];
static const char *g_bad_why[WATCH_BAD_MAX];
static int g_bad_n;

/* Not every modified memref is a pointer chain. rcheevos also builds
   them for arithmetic between direct reads -- AddSource/SubSource
   chains, combining conditions, prev(x)+prev(y) -- and those the
   console serves fine, since every underlying read is a plain address
   already on the watch list. Only RC_OPERATOR_INDIRECT_READ, anywhere
   up the chain, needs a dereference the console cannot do. */

/* Memref -> index, for node_index and direct_index. An entry is a
   hint: the index is checked against the table it names. */
#define PMAP_SIZE 32768 /* a power of two, several times RA_WATCH_MAX */
struct pmap
{
    const void *key[PMAP_SIZE];
    int val[PMAP_SIZE];
    int used;
};
static struct pmap g_node_map, g_direct_map;

/* The table behind both lookups below: open addressing, by pointer. */
static unsigned pmap_slot(const void *k)
{
    uintptr_t x = (uintptr_t)k;

    x ^= x >> 17;
    x *= 0x9E3779B1u;
    return (unsigned)(x ^ (x >> 15)) & (PMAP_SIZE - 1);
}

static void pmap_clear(struct pmap *m)
{
    memset(m->key, 0, sizeof(m->key));
    m->used = 0;
}

/* Adds k, or gives it another value. */
static void pmap_put(struct pmap *m, const void *k, int v)
{
    unsigned i = pmap_slot(k);

    if (k == NULL)
        return;
    while (m->key[i] != NULL && m->key[i] != k)
        i = (i + 1) & (PMAP_SIZE - 1);
    if (m->key[i] == NULL) {
        if (m->used >= PMAP_SIZE * 3 / 4)
            return;            /* full: lookups fall back to a scan */
        m->used++;
    }
    m->key[i] = k;
    m->val[i] = v;
}

/* -1: not there; -2: the map is full, the answer is not certain. */
static int pmap_get(const struct pmap *m, const void *k)
{
    unsigned i = pmap_slot(k);

    while (m->key[i] != NULL) {
        if (m->key[i] == k)
            return m->val[i];
        i = (i + 1) & (PMAP_SIZE - 1);
    }
    return m->used >= PMAP_SIZE * 3 / 4 ? -2 : -1;
}

/* The node that serves m, or -1. A full map is scanned instead. */
static int node_index(const rc_memref_t *m)
{
    int i = pmap_get(&g_node_map, m);

    if (i >= 0 && i < g_node_count && g_node_of[i] == m)
        return i;
    if (i == -2)
        for (i = 0; i < g_node_count; i++)
            if (g_node_of[i] == m)
                return i;
    return -1;
}

/* As node_index(), for the entries. */
static int direct_index(const rc_memref_t *m)
{
    int i = pmap_get(&g_direct_map, m);

    if (i >= 0 && i < g_count && g_direct_of[i] == m)
        return i;
    if (i != -2)
        return -1;
    for (i = 0; i < g_count; i++) {
        if (g_direct_of[i] == m)
            return i;
    }

    return -1;
}

/* PS2 sets often write a pointer step as `I:0xX... & 0x01FFFFFF`,
   cutting the kseg bits off the pointer. The console masks every chain
   address with 0x1FFFFFFF and never reads past 32 MB, so a mask that
   keeps every bit of the 32 MB range changes nothing and is stepped
   over. */
#define RA_PS2_RAM_MASK 0x01FFFFFFu

/* What the base of a chain step is made of: a constant, or some bits of
   an entry or of an earlier node, times a scale, plus a constant. */
#define TERM_CONST  0
#define TERM_DIRECT 1
#define TERM_NODE   2

struct term
{
    int kind;
    int index;      /* entry or node the bits come from */
    int stored;     /* bytes the console reads there */
    unsigned shift; /* first bit used */
    unsigned width; /* bits used, 0 for all of them */
    uint32_t scale;
    uint32_t add;
};

/* Why the last chain step could not compile, for the log. */
static const char *g_why;
#define WHY(r) (g_why = (r), 0)

/* The bits of an operation node, as RA_NODE_IS_OP(), RA_NODE_IS_TERM2()
   and RA_NODE_IS_CONST() in ra_watch.h take them apart. */
#define NODE_OP          (1u << 28)
#define NODE_TERM2       (1u << 29)
#define NODE_TERM2_CONST (1u << 30)

static int node_index(const rc_memref_t *m);

/* A term's node word: where its bits come from and which they are. */
static uint32_t term_word(const struct term *x)
{
    return RA_NODE_PACK((unsigned)x->index, x->kind == TERM_NODE ? 1u : 0u, 4u, x->shift, x->width);
}

/* A op B as a node (b NULL: B is the constant k); its index, or -1. */
static int make_op(const rc_memref_t *m, unsigned op, const struct term *a, const struct term *b, uint32_t k)
{
    int at;

    if (g_node_count + 2 > g_node_cap) {
        g_why = "too many pointer chains";
        g_node_full = 1;                /* build_nodes_ps2() goes by it */
        return -1;
    }
    at = g_node_count;
    g_nodes[at].w = term_word(a) | NODE_OP | (op << 29);
    g_nodes[at].scale = a->scale;
    g_nodes[at].offset = a->add;
    g_node_of[at] = m;
    pmap_put(&g_node_map, m, at);
    if (b != NULL) {
        g_nodes[at + 1].w = term_word(b) | NODE_TERM2;
        g_nodes[at + 1].scale = b->scale;
        g_nodes[at + 1].offset = b->add;
    } else {
        g_nodes[at + 1].w = NODE_TERM2 | NODE_TERM2_CONST;
        g_nodes[at + 1].scale = 0;
        g_nodes[at + 1].offset = k;
    }
    g_node_of[at + 1] = NULL;
    g_node_count += 2;
    return at;
}

/* The whole value of operation node v as a term; 0 when v < 0. */
static int op_term(int v, struct term *t)
{
    if (v < 0)
        return 0;
    memset(t, 0, sizeof(*t));
    t->kind = TERM_NODE;
    t->index = v;
    t->stored = 4;
    t->scale = 1;
    return 1;
}

static int compile_node(const rc_memref_t *m);

/* An operand type that takes a memory value, whichever way. */
static int is_read(uint8_t type)
{
    return type == RC_OPERAND_ADDRESS || type == RC_OPERAND_DELTA || type == RC_OPERAND_PRIOR ||
           type == RC_OPERAND_BCD || type == RC_OPERAND_INVERTED;
}

/* The memref behind a {recall} operand. NULL for a stored constant or
   a recall with nothing stored. Delta and prior operands are handled in
   resolve_operand(). */
static const rc_memref_t *recall_memref(const rc_operand_t *op)
{
    if (op->type != RC_OPERAND_RECALL || !is_read(op->memref_access_type))
        return NULL;
    return op->value.memref;
}

/* A op b, as rcheevos works it out on whole numbers. */
static int const_op(uint8_t op, uint32_t a, uint32_t b, uint32_t *v)
{
    switch (op) {
        case RC_OPERATOR_NONE:            *v = a; return 1;
        case RC_OPERATOR_ADD:
        case RC_OPERATOR_ADD_ACCUMULATOR: *v = a + b; return 1;
        case RC_OPERATOR_SUB:
        case RC_OPERATOR_SUB_ACCUMULATOR: *v = a - b; return 1;
        case RC_OPERATOR_SUB_PARENT:      *v = b - a; return 1;
        case RC_OPERATOR_MULT:            *v = a * b; return 1;
        case RC_OPERATOR_DIV:             *v = b != 0 ? a / b : 0; return b != 0;
        case RC_OPERATOR_MOD:             *v = b != 0 ? a % b : 0; return b != 0;
        case RC_OPERATOR_AND:             *v = a & b; return 1;
        case RC_OPERATOR_XOR:             *v = a ^ b; return 1;
        default:                          return 0;
    }
}

/* 1 for arithmetic on 32-bit whole numbers. A stored sum carries the
   size of its last part, but rcheevos does not cut the sum to it: any
   size but a float counts as a whole number. */
static int whole_number(const rc_modified_memref_t *mm)
{
    return mm->memref.value.size == RC_MEMSIZE_32_BITS ||
           (g_ops && (mm->memref.value.type == RC_VALUE_TYPE_UNSIGNED || mm->memref.value.type == RC_VALUE_TYPE_SIGNED));
}

/* Whether an operand is the same number every frame, and which: a
   constant, a remembered one, a {recall} with nothing remembered before
   it (rcheevos takes 0), or arithmetic on those. */
static int const_operand(const rc_operand_t *op, uint32_t *v)
{
    const rc_modified_memref_t *mm;
    uint32_t a, b;

    if (op->type == RC_OPERAND_CONST ||
        (op->type == RC_OPERAND_RECALL && op->memref_access_type == RC_OPERAND_CONST)) {
        *v = op->value.num;
        return 1;
    }
    if (op->type == RC_OPERAND_RECALL && is_read(op->memref_access_type) && op->value.memref == NULL) {
        *v = 0;
        return 1;
    }
    if (op->type != RC_OPERAND_ADDRESS &&
        !(op->type == RC_OPERAND_RECALL && op->memref_access_type == RC_OPERAND_ADDRESS))
        return 0;
    if (op->size != RC_MEMSIZE_32_BITS || op->value.memref == NULL ||
        op->value.memref->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return 0;
    mm = (const rc_modified_memref_t *)op->value.memref;
    return whole_number(mm) && mm->modifier_type != RC_OPERATOR_INDIRECT_READ &&
           const_operand(&mm->parent, &a) && const_operand(&mm->modifier, &b) &&
           const_op(mm->modifier_type, a, b, v);
}

/* Which bits of the stored value an operand of this size uses. */
static int term_cut(struct term *t, uint8_t size)
{
    unsigned shift = 0, width;

    switch (size) {
        case RC_MEMSIZE_8_BITS:  width = 8; break;
        case RC_MEMSIZE_16_BITS: width = 16; break;
        case RC_MEMSIZE_24_BITS: width = 24; break;
        case RC_MEMSIZE_32_BITS: width = 32; break;
        case RC_MEMSIZE_LOW:     width = 4; break;
        case RC_MEMSIZE_HIGH:    shift = 4; width = 4; break;
        case RC_MEMSIZE_BIT_0:   shift = 0; width = 1; break;
        case RC_MEMSIZE_BIT_1:   shift = 1; width = 1; break;
        case RC_MEMSIZE_BIT_2:   shift = 2; width = 1; break;
        case RC_MEMSIZE_BIT_3:   shift = 3; width = 1; break;
        case RC_MEMSIZE_BIT_4:   shift = 4; width = 1; break;
        case RC_MEMSIZE_BIT_5:   shift = 5; width = 1; break;
        case RC_MEMSIZE_BIT_6:   shift = 6; width = 1; break;
        case RC_MEMSIZE_BIT_7:   shift = 7; width = 1; break;
        default:
            return 0; /* bit counts, big-endian and float reads */
    }

    t->shift = shift;
    t->width = (shift == 0 && width >= (unsigned)t->stored * 8) ? 0 : width;
    return 1;
}

/* Describes the operand a chain step hangs off. Returns 0, with the
   reason (WHY), for an operand the console cannot compute; the set of
   such operands depends on the console's level. */
static int resolve_operand(const rc_operand_t *op, struct term *t)
{
    rc_operand_t recalled;
    int is_recall = op->type == RC_OPERAND_RECALL;
    const rc_memref_t *m;
    const rc_modified_memref_t *mm;
    struct term a, b;

    memset(t, 0, sizeof(*t));
    t->scale = 1;

    /* build_nodes() goes through the chains without these first, then with.
       The reason is kept, here and below. */
    if (is_recall && !g_with_recall)
        return WHY("a remembered value");

    if (const_operand(op, &t->add)) {   /* a constant, or arithmetic on constants */
        t->kind = TERM_CONST;
        return 1;
    }

    /* The remembered value. An inverted or BCD operand kept for {recall}
       comes back plain: rcheevos transforms it only where the operand
       itself carries the type (rc_transform_operand_value). */
    if (is_recall) {
        recalled = *op;
        recalled.type = op->memref_access_type == RC_OPERAND_DELTA || op->memref_access_type == RC_OPERAND_PRIOR
                            ? op->memref_access_type : RC_OPERAND_ADDRESS;
        op = &recalled;
    }

    if (op->type == RC_OPERAND_ADDRESS)
        m = op->value.memref;
    else if (op->type == RC_OPERAND_INVERTED && g_ops) {
        /* ~v within the bits used: all ones minus v. */
        struct term in;
        rc_operand_t plain = *op;
        unsigned bits;

        plain.type = RC_OPERAND_ADDRESS;
        if (!resolve_operand(&plain, &in))
            return 0;
        bits = in.width != 0 ? in.width : (unsigned)in.stored * 8 - in.shift;
        *t = in;
        t->scale = 0u - in.scale;
        t->add = (bits >= 32 ? 0xFFFFFFFFu : ((1u << bits) - 1)) - in.add;
        return 1;
    } else
        return WHY(op->type == RC_OPERAND_DELTA ? "a delta value" : op->type == RC_OPERAND_PRIOR ? "a prior value"
                   : op->type == RC_OPERAND_BCD ? "a BCD value" : op->type == RC_OPERAND_FP ? "a float constant"
                   : op->type == RC_OPERAND_INVERTED ? "an inverted value" : op->type == RC_OPERAND_FUNC ? "a function operand"
                   : "an operand kind the console does not support");
    if (m == NULL)
        return WHY("no memory value");

    /* A plain address, or a chain off a constant that went into the
       list as an entry. */
    if (m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF || direct_index(m) >= 0) {
        t->kind = TERM_DIRECT;
        t->index = direct_index(m);
        if (t->index < 0)
            return WHY("an address not in the list");
        t->stored = (int)g_size[t->index];
        return term_cut(t, op->size) ? 1 : WHY("a read size the console does not cut (little-endian, bit count or float)");
    }

    mm = (const rc_modified_memref_t *)m;

    if (mm->modifier_type == RC_OPERATOR_INDIRECT_READ) {
        t->kind = TERM_NODE;
        t->index = compile_node(m);
        if (t->index < 0)
            return 0;
        t->stored = (int)RA_NODE_SIZE(g_nodes[t->index].w);
        return term_cut(t, op->size) ? 1 : WHY("a read size the console does not cut (little-endian, bit count or float)");
    }

    /* An operation made into a node already. */
    if (g_ops && node_index(m) >= 0 && RA_NODE_IS_OP(g_nodes[node_index(m)].w)) {
        t->kind = TERM_NODE;
        t->index = node_index(m);
        t->stored = 4;
        return term_cut(t, op->size) ? 1 : WHY("a read size the console does not cut (little-endian, bit count or float)");
    }

    /* Arithmetic on the way to the address. */
    if (!whole_number(mm))
        return WHY("arithmetic not on 32 bits");
    if (!resolve_operand(&mm->parent, &a) || !resolve_operand(&mm->modifier, &b))
        return 0;
    /* Two memory values: an operation node. */
    if (a.kind != TERM_CONST && b.kind != TERM_CONST) {
        int v;
        unsigned op = RA_OP_ADD;

        if (!g_ops)
            return WHY("two memory values combined");
        switch (mm->modifier_type) {
            case RC_OPERATOR_ADD:
            case RC_OPERATOR_ADD_ACCUMULATOR:
                break;
            case RC_OPERATOR_MULT: op = RA_OP_MUL; break;
            case RC_OPERATOR_DIV:  op = RA_OP_DIV; break;
            case RC_OPERATOR_MOD:  op = RA_OP_MOD; break;
            case RC_OPERATOR_AND:  op = RA_OP_AND; break;
            case RC_OPERATOR_XOR:  op = RA_OP_XOR; break;
            case RC_OPERATOR_SUB_PARENT: {
                struct term c = a;
                a = b;
                b = c;
            }
                /* fallthrough */
            case RC_OPERATOR_SUB:
            case RC_OPERATOR_SUB_ACCUMULATOR:
                b.scale = 0u - b.scale;
                b.add = 0u - b.add;
                break;
            default:
                return WHY("two memory values combined by an operator the console does not compute");
        }
        v = make_op(m, op, &a, &b, 0);
        return op_term(v, t);
    }

    /* A value and a constant outside the linear terms: divide,
       remainder, xor, a mask with holes or after other arithmetic. */
    if (g_ops && a.kind != TERM_CONST && b.kind == TERM_CONST) {
        unsigned op = 99;

        switch (mm->modifier_type) {
            case RC_OPERATOR_DIV: op = RA_OP_DIV; break;
            case RC_OPERATOR_MOD: op = RA_OP_MOD; break;
            case RC_OPERATOR_XOR: op = RA_OP_XOR; break;
            case RC_OPERATOR_AND:
                if (a.scale == 1 && a.add == 0 && (b.add & RA_PS2_RAM_MASK) == RA_PS2_RAM_MASK)
                    break;              /* stepped over, below */
                if (a.scale != 1 || a.add != 0 || b.add == 0 || (b.add & (b.add + 1)) != 0)
                    op = RA_OP_AND;
                break;
            default:
                break;
        }
        if (op != 99)
            return op_term(make_op(m, op, &a, NULL, b.add), t);
    }

    switch (mm->modifier_type) {
        case RC_OPERATOR_MULT:
            if (b.kind != TERM_CONST) {
                struct term c = a;

                a = b;
                b = c;
            }
            a.scale *= b.add;
            a.add *= b.add;
            break;

        case RC_OPERATOR_ADD:
        case RC_OPERATOR_ADD_ACCUMULATOR:
            if (b.kind != TERM_CONST) {
                struct term c = a;

                a = b;
                b = c;
            }
            a.add += b.add;
            break;

        case RC_OPERATOR_SUB_PARENT: {
            /* Swaps the operands: the value is modifier minus parent. */
            struct term c = a;

            a = b;
            b = c;
        }
            /* fallthrough */
        case RC_OPERATOR_SUB:
        case RC_OPERATOR_SUB_ACCUMULATOR:
            if (b.kind == TERM_CONST) {
                a.add -= b.add;
            } else {
                b.scale = 0u - b.scale;
                b.add = a.add - b.add;
                a = b;
            }
            break;

        case RC_OPERATOR_AND: {
            uint32_t mask = b.add;
            unsigned bits = 0, have;

            if (b.kind != TERM_CONST || a.kind == TERM_CONST || a.scale != 1 || a.add != 0)
                return WHY("a mask after other arithmetic");
            if ((mask & RA_PS2_RAM_MASK) == RA_PS2_RAM_MASK)
                break;
            if (mask == 0 || (mask & (mask + 1)) != 0)
                return WHY("a mask with holes");
            while (mask != 0) {
                bits++;
                mask >>= 1;
            }
            have = a.width != 0 ? a.width : (unsigned)a.stored * 8 - a.shift;
            if (bits < have)
                a.width = bits;
            break;
        }

        default:
            return WHY("an operator the console does not compute (divide, xor, shift...)");
    }

    *t = a;
    return 1;
}

/* Compiles one chain step into a node, whatever it hangs off first, and
   returns the node index. -1 means the console cannot be asked to
   follow it. */
static int compile_node(const rc_memref_t *m)
{
    const rc_modified_memref_t *mm;
    struct term t;
    int size, at;

    if (m == NULL || m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return -1;

    at = node_index(m);
    if (at >= 0)
        return at;

    mm = (const rc_modified_memref_t *)m;
    if (mm->modifier_type != RC_OPERATOR_INDIRECT_READ)
        return -1;
    /* g_why, here and below: the reason, for the log and the survey. */
    if (mm->modifier.type != RC_OPERAND_CONST)
        return (g_why = "an offset taken from memory"), -1;

    /* A constant base is a fixed address: an entry, not a node. */
    if (!resolve_operand(&mm->parent, &t))
        return -1;
    if (t.kind == TERM_CONST)
        return (g_why = "a constant base"), -1;
    if (t.index > 0x0FFF)
        return -1;
    size = memsize_bytes(rc_memref_shared_size(mm->memref.value.size));
    if (g_node_count >= g_node_cap) {
        /* Once, not once per chain: a big set has hundreds. */
        g_why = "too many pointer chains";
        if (!g_node_full) {
            g_node_full = 1;
            log_warn("more than %d pointer chains in this set; the rest stay unsupported", g_node_cap);
        }
        return -1;
    }

    at = g_node_count++;
    g_nodes[at].w = RA_NODE_PACK((unsigned int)t.index, t.kind == TERM_NODE ? 1u : 0u,
                                 (unsigned int)size, t.shift, t.width);
    g_nodes[at].offset = t.add + mm->modifier.value.num;
    g_nodes[at].scale = t.scale;
    g_node_of[at] = m;
    pmap_put(&g_node_map, m, at);
    return at;
}

/* A memref and all that it is worked out from. */
static void mark_deep(const rc_memref_t *m, struct pmap *map)
{
    const rc_modified_memref_t *mm = (const rc_modified_memref_t *)m;
    const rc_operand_t *op[2];
    int i;

    if (m == NULL || pmap_get(map, m) == 1)
        return;
    pmap_put(map, m, 1);
    if (m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return;
    op[0] = &mm->parent;
    op[1] = &mm->modifier;
    for (i = 0; i < 2; i++) {
        if (rc_operand_is_memref(op[i]))
            mark_deep(op[i]->value.memref, map);
        else
            mark_deep(recall_memref(op[i]), map);
    }
}

/* Marks the memrefs of all achievements, unlocked ones too: the console
   keeps its list between sessions, so the list must not depend on unlocks. */
static void mark_achievements(rc_client_t *client, struct pmap *map)
{
    rc_client_subset_info_t *subset;

    for (subset = client->game->subsets; subset != NULL; subset = subset->next) {
        rc_client_achievement_info_t *a = subset->achievements;
        rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;

        for (; a < a_end; a++) {
            const rc_condset_t *cs;
            int pass;

            if (a->trigger == NULL)
                continue;
            for (pass = 0; pass < 2; pass++)
                for (cs = pass == 0 ? a->trigger->requirement : a->trigger->alternative; cs != NULL;
                     cs = pass == 0 ? NULL : cs->next) {
                    const rc_condition_t *c;

                    for (c = cs->conditions; c != NULL; c = c->next) {
                        if (rc_operand_is_memref(&c->operand1))
                            mark_deep(c->operand1.value.memref, map);
                        if (rc_operand_is_memref(&c->operand2))
                            mark_deep(c->operand2.value.memref, map);
                    }
                }
        }
    }
}

/* Every pointer chain in the set, in dependency order: chains without
   {recall} first. With achievements_first the achievements' chains come
   before the rest. Returns 1 when some chain found no room. */
static int build_nodes(rc_client_t *client, int achievements_first)
{
    rc_memrefs_t *pool = client->game->runtime.memrefs;
    rc_modified_memref_list_t *ml;
    int pass;

    g_node_count = 0;
    g_node_full = 0;
    pmap_clear(&g_node_map);
    g_node_cap = client->game->public_.console_id == RC_CONSOLE_PLAYSTATION ? RA_NODE_MAX_PS1
               : g_ps2_level == PS2_LEVEL_OLD ? RA_NODE_MAX_OLD
               : g_ops ? RA_NODE_MAX - 2 : RA_NODE_MAX;
    if (achievements_first) {
        int room = (RA_SNAP_MAX_BYTES - g_bytes) / RA_NODE_PAIR_BYTES;

        /* One fewer than would fit: the snapshot size separates this list
           from an older one on the console, and with every place taken both
           sizes would be equal. */
        g_node_cap = g_node_cap < room ? g_node_cap - 1 : room - 1;
        /* With operations, a list that is full must not be as long as a full one
           without them either: that is why there are 2 fewer above and 3
           here. An operation takes two places, so a full list can be one short. */
        if (g_ops)
            g_node_cap -= 3;
    }

    /* With achievements_first the achievements' chains are compiled
       before the rest; otherwise the pool order stays. */
    {
        size_t total = 0, at;
        unsigned char *needed;

        for (ml = &pool->modified_memrefs; ml != NULL; ml = ml->next)
            total += ml->count;
        needed = (unsigned char *)calloc(total ? total : 1, 1);
        if (needed != NULL) {
            static struct pmap used;   /* the memrefs of achievements */

            pmap_clear(&used);
            if (achievements_first)
                mark_achievements(client, &used);
            at = 0;
            for (ml = &pool->modified_memrefs; ml != NULL; ml = ml->next) {
                uint16_t k;

                for (k = 0; k < ml->count; k++, at++)
                    needed[at] = !achievements_first || pmap_get(&used, &ml->items[k].memref) != -1;
            }
        }
        for (pass = 0; pass < 4; pass++) {
            int want_needed = pass < 2;

            g_with_recall = pass & 1;
            at = 0;
            for (ml = &pool->modified_memrefs; ml != NULL; ml = ml->next) {
                uint16_t k;

                for (k = 0; k < ml->count; k++, at++) {
                    const rc_memref_t *m = &ml->items[k].memref;

                    if ((needed != NULL && needed[at] != want_needed) || (needed == NULL && !want_needed) ||
                        node_index(m) >= 0)
                        continue;
                    compile_node(m);
                }
            }
        }
        free(needed);
    }
    g_with_recall = 0;

    /* Each node costs eight bytes in every snapshot. Over the ceiling
       the whole set would be refused, which would cost the game its
       telemetry as well, so the chains go and the direct reads stay. */
    if (g_bytes + g_node_count * RA_NODE_PAIR_BYTES > RA_SNAP_MAX_BYTES) {
        g_node_full = 1;
        log_warn("%d pointer chains do not fit in a snapshot with %d bytes of direct reads; dropping them",
                 g_node_count, g_bytes);
        g_node_count = 0;
    }

    if (g_node_count > 0)
        log_info("%d pointer chain%s the console resolves every frame",
                 g_node_count, g_node_count == 1 ? "" : "s");
    return g_node_full;
}

/* An achievement is unsupported when it reads through a chain that did
   not compile. A chain that did is served like any other address. */
static const rc_memref_t *g_bad; /* the chain step memref_unsupported() found */

static int memref_unsupported(const rc_memref_t *m)
{
    const rc_modified_memref_t *mm;

    if (m == NULL || m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return 0;

    mm = (const rc_modified_memref_t *)m;
    if (mm->modifier_type == RC_OPERATOR_INDIRECT_READ) {
        if (node_index(m) < 0 && direct_index(m) < 0) {
            g_bad = m;
            return 1;
        }
        return 0;
    }

    if (rc_operand_is_memref(&mm->parent) && memref_unsupported(mm->parent.value.memref))
        return 1;
    if (rc_operand_is_memref(&mm->modifier) && memref_unsupported(mm->modifier.value.memref))
        return 1;
    if (memref_unsupported(recall_memref(&mm->parent)))
        return 1;
    if (memref_unsupported(recall_memref(&mm->modifier)))
        return 1;

    return 0;
}

/* The number of achievements that use a chain left out of the list. */
static int achievements_missing(rc_client_t *client)
{
    rc_client_subset_info_t *subset;
    int n = 0;

    for (subset = client->game->subsets; subset != NULL; subset = subset->next) {
        rc_client_achievement_info_t *a = subset->achievements;
        rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;

        for (; a < a_end; a++) {
            const rc_condset_t *cs;
            int pass, bad = 0;

            if (a->trigger == NULL)
                continue;
            for (pass = 0; pass < 2 && !bad; pass++)
                for (cs = pass == 0 ? a->trigger->requirement : a->trigger->alternative; cs != NULL && !bad;
                     cs = pass == 0 ? NULL : cs->next) {
                    const rc_condition_t *c;

                    for (c = cs->conditions; c != NULL && !bad; c = c->next)
                        bad = (rc_operand_is_memref(&c->operand1) && memref_unsupported(c->operand1.value.memref)) ||
                              (rc_operand_is_memref(&c->operand2) && memref_unsupported(c->operand2.value.memref));
                }
            n += bad;
        }
    }
    return n;
}

/* The nodes for a PS2 or PS1 game. When not all chains fit, the
   achievements' chains go first if that unlocks more of them; in every
   other case the list keeps the pool order, byte for byte. */
static int g_ps2_gained = 0;    /* achievements that work through it, for the survey */

static void build_nodes_ps2(rc_client_t *client)
{
    int before, after;

    g_ps2_gained = 0;
    if (!build_nodes(client, 0) || (before = achievements_missing(client)) == 0)
        return;
    build_nodes(client, 1);
    after = achievements_missing(client);
    if (after < before) {
        log_info("the achievements' pointer chains go first: %d more can unlock. Run 'RA: check game support' "
                 "for this game once, so that the console has the new list", before - after);
        g_ps2_gained = before - after;
        return;
    }
    build_nodes(client, 0);
}

static void count_indirect(rc_client_t *client)
{
    rc_client_game_info_t *game = client->game;
    rc_client_subset_info_t *subset;
    int chained = 0;

    g_indirect = 0;
    g_bad_n = 0;                    /* for watchlist_unreadable() */

    for (subset = game->subsets; subset != NULL; subset = subset->next) {
        rc_client_achievement_info_t *a = subset->achievements;
        rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;

        for (; a < a_end; a++) {
            int bad = 0, good = 0;

            if (a->trigger == NULL)
                continue;

            /* The chains of its conditions: the same ones as
               rc_trigger_contains_memref over the whole pool, without
               a pass over the pool per achievement. */
            {
                const rc_condset_t *cs;
                int pass;

                for (pass = 0; pass < 2; pass++)
                for (cs = pass == 0 ? a->trigger->requirement : a->trigger->alternative; cs != NULL;
                     cs = pass == 0 ? NULL : cs->next) {
                    const rc_condition_t *c;

                    for (c = cs->conditions; c != NULL; c = c->next) {
                        const rc_operand_t *op[2] = {&c->operand1, &c->operand2};
                        int o;

                        for (o = 0; o < 2; o++) {
                            const rc_memref_t *memref;

                            if (!rc_operand_is_memref(op[o]))
                                continue;
                            memref = op[o]->value.memref;
                            if (memref->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
                                continue;
                            if (memref_unsupported(memref))
                                bad = 1;
                            else if (node_index(memref) >= 0)
                                good = 1;
                        }
                    }
                }
            }

            if (bad) {
                /* Compile the step again for the reason, as the build's
                   second pass did (remembered values on): it adds nothing. */
                g_why = NULL;
                g_with_recall = 1;
                compile_node(g_bad);
                g_with_recall = 0;
                if (g_why == NULL)
                    g_why = "a chain step the console cannot follow";
                log_trace("achievement %u \"%s\" uses a chain the console cannot follow; "
                          "it cannot unlock here (%s)", a->public_.id, a->public_.title, g_why);
                if (g_bad_n < WATCH_BAD_MAX) {
                    g_bad_id[g_bad_n] = a->public_.id;
                    g_bad_why[g_bad_n++] = g_why;
                }
            }
            else if (good)
                log_trace("achievement %u \"%s\" reads through a pointer the console follows",
                          a->public_.id, a->public_.title);

            g_indirect += bad;
            chained += (!bad && good);
        }
    }

    if (chained > 0) {
        log_info("%d achievement%s read through pointers the console now follows",
                 chained, chained == 1 ? "" : "s");
    }

    if (g_indirect > 0) {
        log_info("%d achievement%s read through chains that do not compile; they stay active but will not unlock",
                 g_indirect, g_indirect == 1 ? "" : "s");
    }
}

/* ---- Survey: the set's needs with no ceiling ----------------------- */

/* A chain the console could follow, ceilings aside. Reads the result
   of the last watchlist_build. */
static int chain_compilable(const rc_memref_t *m)
{
    return node_index(m) >= 0 || direct_index(m) >= 0;
}

/* Memrefs that locked achievements and leaderboards read, as a flat
   set. A chain's link appears in the conditions itself, but marking
   the parents too keeps the count honest if rcheevos ever changes
   how it builds them. */
struct needed
{
    const rc_memref_t **items;
    int count, cap;
};

static int needed_has(const struct needed *n, const rc_memref_t *m)
{
    int i;

    for (i = 0; i < n->count; i++)
        if (n->items[i] == m)
            return 1;
    return 0;
}

static void needed_add(struct needed *n, const rc_memref_t *m)
{
    const rc_modified_memref_t *mm;

    if (m == NULL || needed_has(n, m) || n->count >= n->cap)
        return;
    n->items[n->count++] = m;

    if (m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return;
    mm = (const rc_modified_memref_t *)m;
    if (rc_operand_is_memref(&mm->parent))
        needed_add(n, mm->parent.value.memref);
    if (rc_operand_is_memref(&mm->modifier))
        needed_add(n, mm->modifier.value.memref);
}

static int memref_needed(rc_client_t *client, const rc_memref_t *m)
{
    rc_client_subset_info_t *subset;

    for (subset = client->game->subsets; subset != NULL; subset = subset->next) {
        rc_client_achievement_info_t *a = subset->achievements;
        rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;
        rc_client_leaderboard_info_t *l = subset->leaderboards;
        rc_client_leaderboard_info_t *l_end = l + subset->public_.num_leaderboards;

        for (; a < a_end; a++) {
            if (a->trigger == NULL || a->public_.state != RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE)
                continue;
            if (rc_trigger_contains_memref(a->trigger, m))
                return 1;
        }
        for (; l < l_end; l++) {
            if (l->lboard == NULL)
                continue;
            if (rc_trigger_contains_memref(&l->lboard->start, m) ||
                rc_trigger_contains_memref(&l->lboard->cancel, m) ||
                rc_trigger_contains_memref(&l->lboard->submit, m) ||
                rc_value_contains_memref(&l->lboard->value, m))
                return 1;
        }
    }

    return 0;
}

/* The RAM window the console reads, and the 16 KB scratchpad RA maps
   right above it, which a PS2 reads too. */
#define CONSOLE_RAM_LOW   0x00080000u
#define CONSOLE_RAM_HIGH  0x02000000u
#define RA_SCRATCH_HIGH   0x02004000u

#define ZONE_SCRATCH 1
#define ZONE_LOW     2

static int addr_zone(uint32_t addr)
{
    if (addr >= CONSOLE_RAM_HIGH && addr < RA_SCRATCH_HIGH)
        return ZONE_SCRATCH;
    if (addr < CONSOLE_RAM_LOW)
        return ZONE_LOW;
    return 0;
}

/* rcheevos folds AddSource and AddAddress into modified memrefs, so a
   condition can reach a plain address only through their parents. */
static int memref_zones(const rc_memref_t *m)
{
    const rc_modified_memref_t *mm;
    int z = 0;

    if (m == NULL)
        return 0;
    if (m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF)
        return addr_zone(m->address);

    mm = (const rc_modified_memref_t *)m;
    if (rc_operand_is_memref(&mm->parent))
        z |= memref_zones(mm->parent.value.memref);
    if (rc_operand_is_memref(&mm->modifier))
        z |= memref_zones(mm->modifier.value.memref);
    return z;
}

static int condset_zones(const rc_condset_t *cs)
{
    const rc_condition_t *c;
    int z = 0;

    for (c = cs != NULL ? cs->conditions : NULL; c != NULL; c = c->next) {
        if (rc_operand_is_memref(&c->operand1))
            z |= memref_zones(c->operand1.value.memref);
        if (rc_operand_is_memref(&c->operand2))
            z |= memref_zones(c->operand2.value.memref);
    }
    return z;
}

static int trigger_zones(const rc_trigger_t *t)
{
    const rc_condset_t *cs;
    int z = condset_zones(t->requirement);

    for (cs = t->alternative; cs != NULL; cs = cs->next)
        z |= condset_zones(cs);
    return z;
}

/* Counts addresses, not memrefs: rcheevos keeps one memref per
   address and size, and a byte read as 8 and 16 bits is one address. */
static void count_unread(rc_client_t *client, struct watch_survey *out)
{
    const rc_memref_list_t *ml;
    const rc_client_subset_info_t *subset;
    uint32_t *seen;
    int total = 0, nseen = 0, i;

    for (ml = &client->game->runtime.memrefs->memrefs; ml != NULL; ml = ml->next)
        total += ml->count;
    seen = calloc((size_t)(total > 0 ? total : 1), sizeof(*seen));
    if (seen == NULL)
        return;

    for (ml = &client->game->runtime.memrefs->memrefs; ml != NULL; ml = ml->next) {
        uint16_t k;

        for (k = 0; k < ml->count; k++) {
            uint32_t addr = ml->items[k].address;
            int zone = addr_zone(addr);

            if (zone == 0)
                continue;
            for (i = 0; i < nseen && seen[i] != addr; i++)
                ;
            if (i < nseen)
                continue;
            seen[nseen++] = addr;
            if (zone == ZONE_SCRATCH)
                out->scratch++;
            else
                out->low++;
            if (zone == ZONE_LOW)
                log_info("survey: address %08X is read as zero on the console", (unsigned)addr);
        }
    }
    free(seen);
    if (out->scratch == 0 && out->low == 0)
        return;

    for (subset = client->game->subsets; subset != NULL; subset = subset->next) {
        const rc_client_achievement_info_t *a = subset->achievements;
        const rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;

        for (; a < a_end; a++) {
            int z;

            if (a->trigger == NULL)
                continue;
            z = trigger_zones(a->trigger);
            if (z & ZONE_SCRATCH)
                log_trace("achievement %u \"%s\" reads the scratchpad", a->public_.id, a->public_.title);
            out->scratch_ach += (z & ZONE_SCRATCH) != 0;
            out->low_ach += (z & ZONE_LOW) != 0;
        }
    }
}

void watchlist_survey(rc_client_t *client, struct watch_survey *out)
{
    rc_memrefs_t *pool;
    rc_memref_list_t *ml;
    rc_modified_memref_list_t *mml;
    rc_client_subset_info_t *subset;
    struct needed need = {NULL, 0, 0};
    int total = 0;

    memset(out, 0, sizeof(*out));
    if (client == NULL || client->game == NULL || client->game->runtime.memrefs == NULL)
        return;
    pool = client->game->runtime.memrefs;

    for (subset = client->game->subsets; subset != NULL; subset = subset->next) {
        rc_client_achievement_info_t *a = subset->achievements;
        rc_client_achievement_info_t *a_end = a + subset->public_.num_achievements;
        rc_client_leaderboard_info_t *l = subset->leaderboards;
        rc_client_leaderboard_info_t *l_end = l + subset->public_.num_leaderboards;

        for (; a < a_end; a++) {
            if (a->trigger == NULL)
                continue;
            out->achievements++;
            if (a->public_.state == RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE)
                out->locked++;
        }
        for (; l < l_end; l++)
            if (l->lboard != NULL)
                out->leaderboards++;
    }

    for (ml = &pool->memrefs; ml != NULL; ml = ml->next)
        total += ml->count;
    for (mml = &pool->modified_memrefs; mml != NULL; mml = mml->next)
        total += mml->count;

    need.cap = total;
    need.items = calloc((size_t)(total > 0 ? total : 1), sizeof(*need.items));
    if (need.items == NULL)
        return;

    /* Pass one: everything a locked achievement or a leaderboard names
       in a condition, then the parents of every chain among them. */
    for (ml = &pool->memrefs; ml != NULL; ml = ml->next) {
        uint16_t k;

        for (k = 0; k < ml->count; k++)
            if (memref_needed(client, &ml->items[k]))
                needed_add(&need, &ml->items[k]);
    }
    for (mml = &pool->modified_memrefs; mml != NULL; mml = mml->next) {
        uint16_t k;

        for (k = 0; k < mml->count; k++)
            if (memref_needed(client, &mml->items[k].memref))
                needed_add(&need, &mml->items[k].memref);
    }

    /* Pass two: the totals, with and without the filter. */
    for (ml = &pool->memrefs; ml != NULL; ml = ml->next) {
        uint16_t k;

        for (k = 0; k < ml->count; k++) {
            const rc_memref_t *m = &ml->items[k];
            int b = memsize_bytes(rc_memref_shared_size(m->value.size));

            out->entries++;
            out->bytes += b;
            if (needed_has(&need, m)) {
                out->need_entries++;
                out->need_bytes += b;
            }
        }
    }
    for (mml = &pool->modified_memrefs; mml != NULL; mml = mml->next) {
        uint16_t k;

        for (k = 0; k < mml->count; k++) {
            const rc_modified_memref_t *mm = &mml->items[k];
            int ok;

            if (mm->modifier_type != RC_OPERATOR_INDIRECT_READ)
                continue;
            ok = chain_compilable(&mm->memref);
            out->chains++;
            out->chains_ok += ok;
            if (needed_has(&need, &mm->memref)) {
                out->need_chains++;
                out->need_chains_ok += ok;
            }
        }
    }

    count_unread(client, out);

    out->snapshot = out->bytes + out->chains_ok * RA_NODE_PAIR_BYTES;
    out->need_snapshot = out->need_bytes + out->need_chains_ok * RA_NODE_PAIR_BYTES;
    free(need.items);
}

static int parts_for(int bytes)
{
    return (bytes + RA_SNAP_CHUNK_BYTES - 1) / RA_SNAP_CHUNK_BYTES;
}

/* One line per view, the ceilings named, so a log from the field can
   be read without the source. */
void watchlist_log_survey(rc_client_t *client)
{
    struct watch_survey s;
    const rc_client_game_t *game = rc_client_get_game_info(client);

    watchlist_survey(client, &s);
    log_info("survey: %s (id %u): %d achievements, %d locked, %d leaderboards",
             game != NULL && game->title != NULL ? game->title : "?", game != NULL ? game->id : 0,
             s.achievements, s.locked, s.leaderboards);
    log_info("survey: whole set: %d addresses (ceiling %d), %d bytes direct, %d chains (%d compile, ceiling %d), snapshot %d bytes (ceiling %d), %d parts of %d",
             s.entries, RA_WATCH_MAX, s.bytes, s.chains, s.chains_ok, g_ps2_level == PS2_LEVEL_OLD ? RA_NODE_MAX_OLD : RA_NODE_MAX,
             s.snapshot, RA_SNAP_MAX_BYTES, parts_for(s.snapshot), RA_SNAP_CHUNK_BYTES);
    log_info("survey: locked + leaderboards: %d addresses, %d bytes direct, %d chains (%d compile), snapshot %d bytes, %d parts",
             s.need_entries, s.need_bytes, s.need_chains, s.need_chains_ok,
             s.need_snapshot, parts_for(s.need_snapshot));
    log_info("survey: %d scratchpad addresses (%d achievements); read as zero by the console: %d below 0x80000 (%d achievements)",
             s.scratch, s.scratch_ach, s.low, s.low_ach);
}

int watchlist_indirect_count(void)
{
    return g_indirect;
}

/* The order of entries here is the order of values in every snapshot;
   the console reads addresses in the order it received them. Pointer
   chains follow as nodes, and their values as (address, value) pairs
   after the direct ones. */
static char g_build_error[96] = "";

const char *watchlist_last_error(void)
{
    return g_build_error;
}

/* Adds each chain off a constant as an entry. One that does not fit is
   left out and gives zero. */
static void add_constant_chains(const rc_memrefs_t *pool, int *count, int *bytes)
{
    const rc_modified_memref_list_t *mml;
    int n = *count, off = *bytes;

    for (mml = &pool->modified_memrefs; mml != NULL; mml = mml->next) {
        uint16_t k;

        for (k = 0; k < mml->count; k++) {
            const rc_modified_memref_t *mm = &mml->items[k];
            uint32_t addr;
            int b;

            if (mm->modifier_type != RC_OPERATOR_INDIRECT_READ ||
                mm->modifier.type != RC_OPERAND_CONST || !const_operand(&mm->parent, &addr))
                continue;

            addr += mm->modifier.value.num;
            b = memsize_bytes(rc_memref_shared_size(mm->memref.value.size));
            if (addr > 0x0FFFFFFFu || n >= RA_WATCH_MAX || off + b > RA_SNAP_MAX_BYTES)
                continue;

            g_addr[n] = addr;
            g_size[n] = (uint8_t)b;
            g_offset[n] = (unsigned int)off;
            g_direct_of[n] = &mm->memref;
            pmap_put(&g_direct_map, &mm->memref, n);
            off += b;
            n++;
        }
    }
    *count = n;
    *bytes = off;
}

int watchlist_build(rc_client_t *client)
{
    rc_memrefs_t *pool;
    rc_memref_list_t *ml;
    int off = 0, n = 0;

    g_count = 0;
    g_bytes = 0;
    pmap_clear(&g_direct_map);
    g_ops = g_ps2_level == PS2_LEVEL_OPS && client != NULL && client->game != NULL &&
            client->game->public_.console_id != RC_CONSOLE_PLAYSTATION;
    g_have_values = 0;
    g_have_nodes = 0;
    g_node_count = 0;
    g_build_error[0] = '\0';

    if (client == NULL || client->game == NULL) {
        snprintf(g_build_error, sizeof(g_build_error), "No achievement set is loaded");
        return 0;
    }

    pool = client->game->runtime.memrefs;
    if (pool == NULL) {
        log_warn("the achievement set has no memory references");
        snprintf(g_build_error, sizeof(g_build_error), "The set reads no memory");
        return 0;
    }

    for (ml = &pool->memrefs; ml != NULL; ml = ml->next) {
        uint16_t k;

        for (k = 0; k < ml->count; k++) {
            rc_memref_t *m = &ml->items[k];
            int b = memsize_bytes(rc_memref_shared_size(m->value.size));

            if (n >= RA_WATCH_MAX) {
                struct watch_survey sv;

                log_warn("more than %d addresses, the watch list does not fit", RA_WATCH_MAX);
                watchlist_log_survey(client);
                watchlist_survey(client, &sv);
                snprintf(g_build_error, sizeof(g_build_error),
                         "Set too big: %d addresses, the ceiling is %d", sv.entries, RA_WATCH_MAX);
                return 0;
            }
            if (off + b > RA_SNAP_MAX_BYTES) {
                struct watch_survey sv;

                log_warn("snapshot exceeds %d bytes, it does not fit in a packet", RA_SNAP_MAX_BYTES);
                watchlist_log_survey(client);
                watchlist_survey(client, &sv);
                snprintf(g_build_error, sizeof(g_build_error),
                         "Set too big: %d bytes a snapshot, the ceiling is %d", sv.snapshot, RA_SNAP_MAX_BYTES);
                return 0;
            }

            if (m->address > 0x0FFFFFFFu)
                continue;                 /* beyond what an entry packs */
            g_addr[n] = m->address;
            g_size[n] = (uint8_t)b;
            g_offset[n] = (unsigned int)off;
            g_direct_of[n] = m;
            pmap_put(&g_direct_map, m, n);
            off += b;
            n++;
        }
    }

    add_constant_chains(pool, &n, &off);

    if (n == 0) {
        log_warn("the achievement set has no direct memory reads");
        snprintf(g_build_error, sizeof(g_build_error), "The set has no direct memory reads");
        return 0;
    }

    g_count = n;
    g_bytes = off;
    log_info("watch list: %d addresses, %d bytes per snapshot", n, off);

    build_nodes_ps2(client);
    count_indirect(client);
    return 1;
}

int watchlist_count(void)
{
    return g_count;
}

int watchlist_bytes(void)
{
    return g_bytes;
}

int watchlist_node_count(void)
{
    return g_node_count;
}

/* The size of the values' buffer, for snapshot_feed_whole(). */
int watchlist_snapshot_bytes(void)
{
    return g_bytes + g_node_count * RA_NODE_PAIR_BYTES;
}

int watchlist_serialize(unsigned char *out, size_t cap, const char *hash)
{
    struct ra_watch_file hdr;
    struct ra_node_file nhdr;
    struct ra_hash_file hhdr;
    int with_hash = hash != NULL && strlen(hash) == RA_HASH_LEN;
    size_t need = sizeof(hdr) + (size_t)g_count * sizeof(unsigned int);
    size_t at;
    int i;

    if (g_node_count > 0)
        need += sizeof(nhdr) + (size_t)g_node_count * sizeof(struct ra_node);
    if (with_hash)
        need += sizeof(hhdr);

    if (g_count == 0 || need > cap)
        return 0;

    hdr.magic = RA_WATCH_MAGIC;
    hdr.version = RA_WATCH_VERSION;
    hdr.count = (unsigned int)g_count;
    /* Direct values only: the console adds the pairs itself. */
    hdr.bytes = (unsigned int)g_bytes;
    memcpy(out, &hdr, sizeof(hdr));
    at = sizeof(hdr);

    /* The table is kept unpacked (g_addr, g_size): packed here. */
    for (i = 0; i < g_count; i++, at += sizeof(unsigned int)) {
        unsigned int w = RA_WATCH_PACK(g_addr[i], g_size[i]);
        memcpy(out + at, &w, sizeof(unsigned int));
    }

    if (g_node_count > 0) {
        nhdr.magic = RA_NODE_MAGIC;
        for (i = 0; i < g_node_count; i++)
            if (RA_NODE_IS_OP(g_nodes[i].w))
                nhdr.magic = RA_NODE_MAGIC_OPS;
        nhdr.count = (unsigned int)g_node_count;
        memcpy(out + at, &nhdr, sizeof(nhdr));
        at += sizeof(nhdr);

        for (i = 0; i < g_node_count; i++, at += sizeof(struct ra_node))
            memcpy(out + at, &g_nodes[i], sizeof(struct ra_node));
    }

    if (with_hash) {
        hhdr.magic = RA_HASH_MAGIC;
        memcpy(hhdr.hash, hash, RA_HASH_LEN);
        memcpy(out + at, &hhdr, sizeof(hhdr));
    }

    return (int)need;
}

int watchlist_locate(const rc_memref_t *m, int *is_node)
{
    int at = direct_index(m);

    *is_node = 0;
    if (at < 0) {
        at = node_index(m);
        *is_node = 1;
    }
    return at;
}

void watchlist_entry_info(int i, unsigned int *address, unsigned int *size, unsigned int *offset)
{
    *address = g_addr[i];
    *size = g_size[i];
    *offset = g_offset[i];
}

int watchlist_have_nodes(void)
{
    return g_have_nodes;
}

unsigned char *watchlist_values(void)
{
    return g_values;
}

void watchlist_set_have_values(int have)
{
    g_have_values = have;
}

void watchlist_set_have_nodes(int have)
{
    g_have_nodes = have;
}

/* Must return exactly num_bytes or nothing. A short read of a direct
   memref makes rcheevos disable every achievement using it for the rest
   of the session.

   Before the first snapshot rcheevos probes each memref once to check
   that the address is readable. Answering "unreadable" would disable
   the achievements, so zeros are returned with a full count. */
uint32_t watchlist_read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes,
                               rc_client_t *client)
{
    static int g_next;              /* where the last answer was */
    int i, k;

    (void)client;
    if (g_next >= g_count)
        g_next = 0;

    if (!g_have_values) {
        memset(buffer, 0, num_bytes);
        return num_bytes;
    }

    /* Requests come nearly in the list's order, so the search starts
       at the last hit. */
    for (k = 0; k < g_count; k++) {
        unsigned int a, n;

        i = g_next + k < g_count ? g_next + k : g_next + k - g_count;
        a = g_addr[i];
        n = g_size[i];

        if (address >= a && address + num_bytes <= a + n) {
            unsigned int off = g_offset[i] + (address - a);

            if (off + num_bytes > (unsigned int)g_bytes)
                return 0;

            memcpy(buffer, &g_values[off], num_bytes);
            g_next = i + 1 < g_count ? i + 1 : 0;
            return num_bytes;
        }
    }

    /* Not a fixed address: rcheevos has walked a pointer chain and is
       asking for what it landed on. The console walked the same chain in
       the same frame and says where it ended up, so the answer is a
       lookup by that address rather than a second walk here that could
       disagree with it. */
    if (g_have_nodes) {
        const unsigned char *pair = &g_values[g_bytes];

        for (i = 0; i < g_node_count; i++, pair += RA_NODE_PAIR_BYTES) {
            unsigned int a = load_le32(pair);
            unsigned int n = RA_NODE_SIZE(g_nodes[i].w);

            /* Address 0: the chain led nowhere this frame. */
            if (a == 0)
                continue;

            if (address >= a && address + num_bytes <= a + n) {
                unsigned int v = load_le32(pair + 4);
                unsigned char b[4];

                b[0] = (unsigned char)v;
                b[1] = (unsigned char)(v >> 8);
                b[2] = (unsigned char)(v >> 16);
                b[3] = (unsigned char)(v >> 24);
                memcpy(buffer, b + (address - a), num_bytes);
                return num_bytes;
            }
        }
    }

    return 0;
}

/* ---- What the console can do ------------------------------------- */

/* Sets the level the next list is built for. A console drops all chains
   of a list longer than its ceiling, and all operation nodes it cannot
   compute. */
void watchlist_set_ps2_level(int level)
{
    g_ps2_level = level;
}

int watchlist_ps2_level(void)
{
    return g_ps2_level;
}

/* See build_nodes_ps2(). */
int watchlist_ps2_gained(void)
{
    return g_ps2_gained;
}

/* ---- For the survey and the log -------------------------------- */

int watchlist_unreadable(unsigned *ids, const char **why, int max)
{
    int i;

    for (i = 0; i < g_bad_n && i < max; i++) {
        if (ids != NULL)
            ids[i] = g_bad_id[i];
        if (why != NULL)
            why[i] = g_bad_why[i];
    }
    return g_bad_n;
}

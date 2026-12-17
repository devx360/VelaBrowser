#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct xc_jsc_opcode_result {
    unsigned long bytecode_ids;
    unsigned long total_opcode_ids;
    unsigned long add_opcode_id;
    unsigned long add_operands;
    unsigned long instruction_byte_size;
    unsigned long cloop_no_jit_ok;
    unsigned long opcode_id_ok;
    unsigned long narrow_decode_ok;
    unsigned long wide16_decode_ok;
    unsigned long wide32_decode_ok;
    unsigned long branch_classification_ok;
    unsigned long terminal_classification_ok;
    unsigned long opcode_names_ok;
    unsigned long stream_walk_ok;
} xc_jsc_opcode_result;

int xc_jsc_opcode_test(xc_jsc_opcode_result* out);

#ifdef __cplusplus
}
#endif

DATABEND_FIELD(DatabendMode, mode, DatabendMode::buffer_slip, 0, 1)
DATABEND_FIELD(DatabendBitOperation, bit_operation, DatabendBitOperation::flip, 0, 1)
DATABEND_FIELD(bool, preserve_alpha, true, 0, 1)
#define DATABEND_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, SPATIAL, LABEL, TIP) DATABEND_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH)
#include "databend_numbers.inc"
#undef DATABEND_NUMBER

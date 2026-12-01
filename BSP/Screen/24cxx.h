#ifndef FOURTH_TASK_24CXX_H
#define FOURTH_TASK_24CXX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void AT24CXX_Init(void);
bool AT24CXX_Read(uint16_t address, uint8_t *data, size_t length);
/* Starts one byte write. Caller must allow 10 ms before the next operation. */
bool AT24CXX_WriteOneByte(uint16_t address, uint8_t value);

#endif

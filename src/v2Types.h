#ifndef V2_TYPES_H_
#define V2_TYPES_H_

//
// FILE            v2Types.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// v2GetTypes - GET /v2/types
//
extern bool v2GetTypes(void);



// -----------------------------------------------------------------------------
//
// v2GetType - GET /v2/types/{type}
//
extern bool v2GetType(void);

#endif  // V2_TYPES_H_

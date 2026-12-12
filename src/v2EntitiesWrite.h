#ifndef V2_ENTITIES_WRITE_H_
#define V2_ENTITIES_WRITE_H_

//
// FILE            v2EntitiesWrite.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// The NGSIv2 write routes: each makes its NGSIv2 body NGSI-LD's (v2EntityToLd) and runs the NGSI-LD service routine
// of the operation - the broker's NGSI-LD API underneath, nothing of its own
//
extern bool v2PostEntities(void);
extern bool v2DeleteEntity(void);

#endif  // V2_ENTITIES_WRITE_H_

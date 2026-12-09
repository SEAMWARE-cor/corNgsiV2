#ifndef V2_ENTITIES_H_
#define V2_ENTITIES_H_

//
// FILE            v2Entities.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// v2GetEntities - GET /v2/entities
//
extern bool v2GetEntities(void);



// -----------------------------------------------------------------------------
//
// v2GetEntity - GET /v2/entities/{entityId}
//
extern bool v2GetEntity(void);
extern bool v2GetEntityAttrs(void);
extern bool v2GetEntityAttr(void);
extern bool v2GetEntityAttrValue(void);

#endif  // V2_ENTITIES_H_

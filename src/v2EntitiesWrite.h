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



// -----------------------------------------------------------------------------
//
// The attribute routes of an entity - POST, PATCH, PUT /v2/entities/{entityId}/attrs, PUT and DELETE
// /v2/entities/{entityId}/attrs/{attrName}, PUT /v2/entities/{entityId}/attrs/{attrName}/value
//
extern bool v2PostEntityAttrs(void);
extern bool v2PatchEntityAttrs(void);
extern bool v2PutEntityAttrs(void);
extern bool v2PutEntityAttr(void);
extern bool v2PutEntityAttrValue(void);
extern bool v2DeleteEntityAttr(void);

// -----------------------------------------------------------------------------
//
// v2PostOpUpdate - POST /v2/op/update
//
extern bool v2PostOpUpdate(void);



// -----------------------------------------------------------------------------
//
// v2PostOpNotify - POST /v2/op/notify
//
extern bool v2PostOpNotify(void);



#endif  // V2_ENTITIES_WRITE_H_

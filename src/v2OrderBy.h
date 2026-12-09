#ifndef V2_ORDER_BY_H_
#define V2_ORDER_BY_H_

//
// FILE            v2OrderBy.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// v2OrderBySet - NGSIv2's orderBy (kept as sent in corNgsild.orderBy by the param hook) as the query's NGSI-LD order
//
// Called after v2GeoSet: geo:distance is the distance from the reference point of the geo-query.
// false: the 400 is set
//
extern bool v2OrderBySet(void);

#endif  // V2_ORDER_BY_H_

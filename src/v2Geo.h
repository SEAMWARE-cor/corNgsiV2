#ifndef V2_GEO_H_
#define V2_GEO_H_

//
// FILE            v2Geo.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// v2GeoSet - the query's geo-query: NGSIv2's (georel, geometry, coords - lat,lon) translated to NGSI-LD's, or
//            NGSI-LD's (georel, geometry, coordinates - GeoJSON) as is. false: the 400 is set
//
extern bool v2GeoSet(void);

#endif  // V2_GEO_H_

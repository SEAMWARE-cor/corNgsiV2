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

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode



// -----------------------------------------------------------------------------
//
// v2GeoSet - the query's geo-query: NGSIv2's (georel, geometry, coords - lat,lon) translated to NGSI-LD's, or
//            NGSI-LD's (georel, geometry, coordinates - GeoJSON) as is. false: the 400 is set
//
extern bool v2GeoSet(void);



// -----------------------------------------------------------------------------
//
// v2GeoValueToLd - an NGSIv2 geo attribute's value as the GeoJSON geometry of an NGSI-LD GeoProperty: geo:point
//                  ("lat, lon") a Point, geo:line a LineString, geo:polygon a Polygon (closed if it is not), geo:box
//                  (two opposite corners) the Polygon of its four corners, the south-west one first.
//                  NULL: the value is not one of the type's
//
extern CorNode* v2GeoValueToLd(const char* v2Type, CorNode* valueP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2GeoValueFromLd - the reverse: an NGSI-LD GeoProperty's geometry as the value of the NGSIv2 geo type its valueType
//                    names (geo:point, geo:line, geo:polygon, geo:box); NULL: not that type's geometry - shown as it is
//
extern CorNode* v2GeoValueFromLd(const char* v2Type, CorNode* valueP, CorAlloc* allocP);

// -----------------------------------------------------------------------------
//
// v2GeoToLd - NGSIv2's geo-query (georel, geometry, coords) as NGSI-LD's, checked; false: the 400 is set
//
extern bool v2GeoToLd(const char* georel, const char* geometry, const char* coords, const char** ldGeorelP, const char** ldGeometryP, char** ldCoordinatesP);



#endif  // V2_GEO_H_

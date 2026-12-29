//
// FILE            v2Geo.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <math.h>                                       // isfinite
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdlib.h>                                     // strtod
#include <stdio.h>                                      // snprintf
#include <string.h>                                     // strcmp, strlen, memcpy, strchr, strncmp

#include "corBase/corFloatTrim.h"                       // corFloatTrim
#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeFloat, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldParamHook
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*
#include "corNgsild/ldCheckGeo.h"                       // ldCheckGeoQuery
#include "corNgsild/ldTermId.h"                         // ldNodeRename

#include "v2Geo.h"                                      // Own interface



// -----------------------------------------------------------------------------
//
// geoError - the translation's 400
//
static bool geoError(const char* detail, const char* value)
{
  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid geo-query", "%s: '%s'", detail, value);
  return false;
}



// -----------------------------------------------------------------------------
//
// Pair - one NGSIv2 coordinate pair, its two numbers as the client wrote them (or JSON's: numberParse)
//
typedef struct Pair
{
  const char* lat;
  int         latLen;
  const char* lon;
  int         lonLen;
  double      latValue;
  double      lonValue;
} Pair;



// -----------------------------------------------------------------------------
//
// v2NumberParse -
//
bool v2NumberParse(const char* s, int len, double* valueP, bool* jsonP)
{
  int  ix       = 0;
  int  intStart;
  int  intLen;
  int  fraction = 0;
  bool point    = false;
  bool plus     = (len > 0) && (s[0] == '+');
  char buf[352];                                           // DBL_MAX has 309 digits

  if ((len <= 0) || (len >= (int) sizeof(buf)))
    return false;

  if ((s[0] == '+') || (s[0] == '-'))
    ++ix;

  for (intStart = ix; (ix < len) && (s[ix] >= '0') && (s[ix] <= '9'); ix++)
    ;
  intLen = ix - intStart;

  if ((ix < len) && (s[ix] == '.'))
  {
    int start = ++ix;

    while ((ix < len) && (s[ix] >= '0') && (s[ix] <= '9'))
      ++ix;

    point    = true;
    fraction = ix - start;
  }

  if (intLen + fraction == 0)
    return false;

  if ((ix < len) && ((s[ix] == 'e') || (s[ix] == 'E')))
  {
    ++ix;
    if ((ix < len) && ((s[ix] == '+') || (s[ix] == '-')))
      ++ix;

    int start = ix;

    while ((ix < len) && (s[ix] >= '0') && (s[ix] <= '9'))
      ++ix;

    if (ix == start)
      return false;
  }

  if (ix != len)
    return false;

  memcpy(buf, s, len);
  buf[len] = 0;
  *valueP  = strtod(buf, NULL);

  if (isfinite(*valueP) == 0)
    return false;

  if (jsonP != NULL)
    *jsonP = (plus == false) && (intLen > 0) && ((intLen == 1) || (s[intStart] != '0')) && ((point == false) || (fraction > 0));

  return true;
}



// -----------------------------------------------------------------------------
//
// numberParse - a number from s, up to the first of the stop characters (or the end); its text in *startP, *lenP - as JSON
//               writes it, when the client's is no JSON number ("+40", ".5")
//
static const char* numberParse(const char* s, const char* stops, const char** startP, int* lenP, double* valueP)
{
  while (*s == ' ')
    ++s;

  const char* start = s;

  while ((*s != 0) && (strchr(stops, *s) == NULL))
    ++s;

  const char* end = s;

  while ((end > start) && (end[-1] == ' '))
    --end;

  int  len  = end - start;
  bool json = true;

  if (v2NumberParse(start, len, valueP, &json) == false)
    return NULL;

  if (json == false)
  {
    char* text = corAlloc(corRest.kallocP, 32);

    len   = snprintf(text, 32, "%.15g", *valueP);
    start = text;
  }

  *startP = start;
  *lenP   = len;

  return s;
}



// -----------------------------------------------------------------------------
//
// coordsParse - NGSIv2's coords: "lat,lon;lat,lon;..." into pairV (as many as coords has ';', and one); the number of pairs,
//               -1 on error
//
static int coordsParse(const char* coords, Pair* pairV)
{
  const char* s = coords;
  int         n = 0;

  while (true)
  {
    Pair* pP = &pairV[n];

    if ((s = numberParse(s, ",;", &pP->lat, &pP->latLen, &pP->latValue)) == NULL) return -1;
    if (*s != ',') return -1;
    if ((s = numberParse(s + 1, ",;", &pP->lon, &pP->lonLen, &pP->lonValue)) == NULL) return -1;

    if ((pP->latValue < -90) || (pP->latValue > 90) || (pP->lonValue < -180) || (pP->lonValue > 180))
      return -1;

    ++n;

    if (*s == 0)
      return n;
    if (*s != ';')
      return -1;
    ++s;
  }
}



// -----------------------------------------------------------------------------
//
// pairOut - one pair as GeoJSON: [lon,lat], the digits of the Pair
//
static int pairOut(char* out, const char* lon, int lonLen, const char* lat, int latLen)
{
  int ix = 0;

  out[ix++] = '[';
  memcpy(&out[ix], lon, lonLen);  ix += lonLen;
  out[ix++] = ',';
  memcpy(&out[ix], lat, latLen);  ix += latLen;
  out[ix++] = ']';

  return ix;
}



// -----------------------------------------------------------------------------
//
// coordinatesFromV2 - NGSIv2's geometry + coords as NGSI-LD's geometry + coordinates (GeoJSON, lon before lat)
//
//   point     one pair                   Point        [lon,lat]
//   line      two pairs or more          LineString   [[lon,lat],...]
//   polygon   four pairs or more         Polygon      [[[lon,lat],...]]
//   box       two pairs: opposite corners  Polygon    the box's four corners, closed
//
static bool coordinatesFromV2(const char* geometry, const char* coords, const char** ldGeometryP, char** ldCoordinatesP)
{
  int pairMax = 1;

  for (const char* cP = coords; *cP != 0; cP++)
  {
    if (*cP == ';')
      ++pairMax;
  }

  Pair* pairV = (Pair*) corAlloc(corRest.kallocP, pairMax * sizeof(Pair));
  int   pairs = coordsParse(coords, pairV);

  if (pairs < 0)
    return geoError("coords must be lat,lon pairs separated by ';' (latitude -90..90, longitude -180..180)", coords);

  int size = 160;

  for (int pIx = 0; pIx < pairs; pIx++)
    size += 3 * (pairV[pIx].latLen + pairV[pIx].lonLen) + 8;       // a box writes its corners' numbers more than once

  char* out = corAlloc(corRest.kallocP, size);
  int   ix  = 0;

  if (strcmp(geometry, "point") == 0)
  {
    if (pairs != 1)
      return geoError("geometry point takes one coordinate pair", coords);

    *ldGeometryP = "Point";
    ix = pairOut(out, pairV[0].lon, pairV[0].lonLen, pairV[0].lat, pairV[0].latLen);
  }
  else if ((strcmp(geometry, "line") == 0) || (strcmp(geometry, "polygon") == 0))
  {
    bool polygon = (geometry[0] == 'p');

    if ((polygon == false) && (pairs < 2))
      return geoError("geometry line takes two coordinate pairs or more", coords);
    if ((polygon == true) && (pairs < 4))
      return geoError("geometry polygon takes four coordinate pairs or more, the last one the first one", coords);

    *ldGeometryP = (polygon == true)? "Polygon" : "LineString";

    if (polygon == true)
      out[ix++] = '[';
    out[ix++] = '[';
    for (int pIx = 0; pIx < pairs; pIx++)
    {
      if (pIx != 0)
        out[ix++] = ',';
      ix += pairOut(&out[ix], pairV[pIx].lon, pairV[pIx].lonLen, pairV[pIx].lat, pairV[pIx].latLen);
    }
    out[ix++] = ']';
    if (polygon == true)
      out[ix++] = ']';
  }
  else if (strcmp(geometry, "box") == 0)
  {
    if (pairs != 2)
      return geoError("geometry box takes two coordinate pairs, opposite corners", coords);

    int s = (pairV[0].latValue <= pairV[1].latValue)? 0 : 1;   // south
    int w = (pairV[0].lonValue <= pairV[1].lonValue)? 0 : 1;   // west
    int n = 1 - s;
    int e = 1 - w;

    *ldGeometryP = "Polygon";

    out[ix++] = '[';
    out[ix++] = '[';
    ix += pairOut(&out[ix], pairV[w].lon, pairV[w].lonLen, pairV[s].lat, pairV[s].latLen);  out[ix++] = ',';
    ix += pairOut(&out[ix], pairV[e].lon, pairV[e].lonLen, pairV[s].lat, pairV[s].latLen);  out[ix++] = ',';
    ix += pairOut(&out[ix], pairV[e].lon, pairV[e].lonLen, pairV[n].lat, pairV[n].latLen);  out[ix++] = ',';
    ix += pairOut(&out[ix], pairV[w].lon, pairV[w].lonLen, pairV[n].lat, pairV[n].latLen);  out[ix++] = ',';
    ix += pairOut(&out[ix], pairV[w].lon, pairV[w].lonLen, pairV[s].lat, pairV[s].latLen);
    out[ix++] = ']';
    out[ix++] = ']';
  }
  else
    return geoError("geometry must be point, line, polygon or box", geometry);

  out[ix] = 0;
  *ldCoordinatesP = out;

  return true;
}



// -----------------------------------------------------------------------------
//
// georelFromV2 - NGSIv2's georel as NGSI-LD's
//
//   near;maxDistance:N;minDistance:M   near;maxDistance==N;minDistance==M
//   coveredBy                          within
//   intersects, equals, disjoint       the same
//
static char* georelFromV2(const char* georel)
{
  const char* semi   = strchr(georel, ';');
  int         relLen = (semi != NULL)? semi - georel : (int) strlen(georel);
  const char* ldRel;

  if      ((relLen == 4)  && (strncmp(georel, "near",       4)  == 0))  ldRel = "near";
  else if ((relLen == 9)  && (strncmp(georel, "coveredBy",  9)  == 0))  ldRel = "within";
  else if ((relLen == 10) && (strncmp(georel, "intersects", 10) == 0))  ldRel = "intersects";
  else if ((relLen == 6)  && (strncmp(georel, "equals",     6)  == 0))  ldRel = "equals";
  else if ((relLen == 8)  && (strncmp(georel, "disjoint",   8)  == 0))  ldRel = "disjoint";
  else
  {
    geoError("georel must be near, coveredBy, intersects, equals or disjoint", georel);
    return NULL;
  }

  char* out = corAlloc(corRest.kallocP, 2 * strlen(georel) + 16);   // each ':' becomes "=="
  int   ix  = strlen(ldRel);

  memcpy(out, ldRel, ix);

  while (semi != NULL)   // the modifiers: name:value -> name==value
  {
    const char* mod   = semi + 1;
    const char* colon = strchr(mod, ':');

    semi = strchr(mod, ';');

    if ((colon == NULL) || ((semi != NULL) && (colon > semi)))
    {
      geoError("a georel modifier is name:value", georel);
      return NULL;
    }

    int nameLen  = colon - mod;
    int valueLen = (semi != NULL)? semi - (colon + 1) : (int) strlen(colon + 1);

    out[ix++] = ';';
    memcpy(&out[ix], mod, nameLen);           ix += nameLen;
    out[ix++] = '=';
    out[ix++] = '=';
    memcpy(&out[ix], colon + 1, valueLen);    ix += valueLen;
  }

  out[ix] = 0;

  return out;
}



// -----------------------------------------------------------------------------
//
// v2GeoToLd - NGSIv2's geo-query (georel, geometry, coords) as NGSI-LD's (georel, geometry, coordinates - a JSON text),
//             checked as NGSI-LD's validator checks one: the shape (ranges, a polygon closed and not crossing itself),
//             and coveredBy (NGSI-LD's within) only with an area. false: the 400 is set
//
bool v2GeoToLd(const char* georel, const char* geometry, const char* coords, const char** ldGeorelP, const char** ldGeometryP, char** ldCoordinatesP)
{
  if ((georel == NULL) || (geometry == NULL) || (coords == NULL))
    return geoError("a geo-query needs georel, geometry and coords", (coords != NULL)? coords : (georel != NULL)? georel : geometry);

  char* ldGeorel = georelFromV2(georel);

  if ((ldGeorel == NULL) || (coordinatesFromV2(geometry, coords, ldGeometryP, ldCoordinatesP) == false))
    return false;

  if (ldCheckGeoQuery(*ldGeometryP, *ldCoordinatesP, "coords") == false)
    return false;

  if ((strncmp(ldGeorel, "within", 6) == 0) && (strcmp(*ldGeometryP, "Polygon") != 0))
    return geoError("georel coveredBy needs an area: geometry polygon or box", geometry);

  *ldGeorelP = ldGeorel;
  return true;
}



// -----------------------------------------------------------------------------
//
// v2GeoSet - the query's geo-query: NGSIv2's (coords) translated, or NGSI-LD's (coordinates) as is
//
// NGSIv2's without geoproperty is on any GeoProperty (geoproperty=*, coraine's doc/geo-queries.md); NGSI-LD's on
// location, as NGSI-LD has it.
//
// The param hook kept georel and geometry as sent, since their grammar depends on which of the two is used; coords
// is kept by the broker's hook, coordinates parsed by it. Here both forms end in the broker's hook, as NGSI-LD's.
//
bool v2GeoSet(void)
{
  const char* georel   = corNgsild.georel;
  const char* geometry = corNgsild.geometry;

  corNgsild.georel   = NULL;
  corNgsild.geometry = NULL;

  if (corNgsild.coords != NULL)
  {
    if (corNgsild.coordinates != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "coords (NGSIv2) and coordinates (NGSI-LD): one geo-query per request");
      return false;
    }

    const char* ldGeorel;
    const char* ldGeometry;
    char*       ldCoordinates;

    if (v2GeoToLd(georel, geometry, corNgsild.coords, &ldGeorel, &ldGeometry, &ldCoordinates) == false)
      return false;

    ldParamHook("georel",      ldGeorel);
    ldParamHook("geometry",    ldGeometry);
    ldParamHook("coordinates", ldCoordinates);

    // NGSIv2's geo-query is on the entity's geo attribute, whatever its name (Orion's one per entity): without
    // geoproperty, any GeoProperty (the broker's geoproperty=*). NGSI-LD's form below keeps NGSI-LD's default, location.
    if (corNgsild.geoproperty == NULL)
      corNgsild.geoproperty = (char*) "*";
  }
  else
  {
    if (georel != NULL)
      ldParamHook("georel", georel);
    if ((geometry != NULL) && (corRest.out.problemType == NULL))
      ldParamHook("geometry", geometry);
  }

  return (corRest.out.problemType == NULL);
}



// -----------------------------------------------------------------------------
//
// lonLatNode - NGSIv2's "lat, lon" as GeoJSON's [lon, lat]; NULL: not a coordinate pair
//
static CorNode* lonLatNode(CorNode* stringP, CorAlloc* allocP)
{
  if ((stringP == NULL) || (stringP->type != CorString))
    return NULL;

  const char* start;
  int         len;
  double      lat;
  double      lon;
  const char* s = numberParse(stringP->value.s, ",", &start, &len, &lat);

  if ((s == NULL) || (*s != ','))
    return NULL;

  s = numberParse(s + 1, ",", &start, &len, &lon);

  if ((s == NULL) || (*s != 0) || (lat < -90) || (lat > 90) || (lon < -180) || (lon > 180))
    return NULL;

  CorNode* pairP = corTreeArray(allocP, NULL);

  corTreeChildAdd(pairP, corTreeFloat(allocP, NULL, lon));
  corTreeChildAdd(pairP, corTreeFloat(allocP, NULL, lat));

  return pairP;
}



// -----------------------------------------------------------------------------
//
// v2GeoValueToLd -
//
CorNode* v2GeoValueToLd(const char* v2Type, CorNode* valueP, CorAlloc* allocP)
{
  const char* geometry;
  CorNode*    coordinatesP;

  if (strcmp(v2Type, "geo:point") == 0)
  {
    geometry     = "Point";
    coordinatesP = lonLatNode(valueP, allocP);

    if (coordinatesP == NULL)
      return NULL;
  }
  else
  {
    if ((valueP == NULL) || (valueP->type != CorArray))
      return NULL;

    int      points = 0;
    CorNode* ringP  = corTreeArray(allocP, NULL);

    for (CorNode* pointP = valueP->value.head; pointP != NULL; pointP = pointP->next)
    {
      CorNode* pairP = lonLatNode(pointP, allocP);

      if (pairP == NULL)
        return NULL;

      corTreeChildAdd(ringP, pairP);
      ++points;
    }

    if (strcmp(v2Type, "geo:line") == 0)
    {
      if (points < 2)
        return NULL;

      geometry     = "LineString";
      coordinatesP = ringP;
    }
    else if (strcmp(v2Type, "geo:polygon") == 0)
    {
      if (points < 3)
        return NULL;

      //
      // NGSIv2 asks for the ring closed, the last point the first; one that is not gets closed
      //
      CorNode* firstP = ringP->value.head;
      CorNode* lastP  = ringP->value.tail;

      if ((firstP->value.head->value.f != lastP->value.head->value.f) || (firstP->value.head->next->value.f != lastP->value.head->next->value.f))
      {
        CorNode* closeP = corTreeArray(allocP, NULL);

        corTreeChildAdd(closeP, corTreeFloat(allocP, NULL, firstP->value.head->value.f));
        corTreeChildAdd(closeP, corTreeFloat(allocP, NULL, firstP->value.head->next->value.f));
        corTreeChildAdd(ringP, closeP);
        ++points;
      }

      if (points < 4)
        return NULL;

      geometry     = "Polygon";
      coordinatesP = corTreeArray(allocP, NULL);
      corTreeChildAdd(coordinatesP, ringP);
    }
    else if (strcmp(v2Type, "geo:box") == 0)
    {
      if (points != 2)
        return NULL;

      double lon0 = ringP->value.head->value.head->value.f;
      double lat0 = ringP->value.head->value.head->next->value.f;
      double lon1 = ringP->value.tail->value.head->value.f;
      double lat1 = ringP->value.tail->value.head->next->value.f;
      double w    = (lon0 <= lon1) ? lon0 : lon1;
      double e    = (lon0 <= lon1) ? lon1 : lon0;
      double s    = (lat0 <= lat1) ? lat0 : lat1;
      double n    = (lat0 <= lat1) ? lat1 : lat0;
      double cornerV[5][2] = { { w, s }, { e, s }, { e, n }, { w, n }, { w, s } };   // the south-west corner first: v2GeoValueFromLd

      ringP = corTreeArray(allocP, NULL);

      for (int ix = 0; ix < 5; ix++)
      {
        CorNode* pairP = corTreeArray(allocP, NULL);

        corTreeChildAdd(pairP, corTreeFloat(allocP, NULL, cornerV[ix][0]));
        corTreeChildAdd(pairP, corTreeFloat(allocP, NULL, cornerV[ix][1]));
        corTreeChildAdd(ringP, pairP);
      }

      geometry     = "Polygon";
      coordinatesP = corTreeArray(allocP, NULL);
      corTreeChildAdd(coordinatesP, ringP);
    }
    else
      return NULL;
  }

  CorNode* geoP = corTreeObject(allocP, NULL);

  ldNodeRename(coordinatesP, "coordinates");
  corTreeChildAdd(geoP, corTreeString(allocP, "type", geometry));
  corTreeChildAdd(geoP, coordinatesP);

  return geoP;
}



// -----------------------------------------------------------------------------
//
// numberOut - a GeoJSON number as text, the broker's JSON rendering of it
//
static int numberOut(char* out, CorNode* numberP)
{
  if (numberP->type == CorInt)
    return snprintf(out, 32, "%lld", numberP->value.i);

  corFloatTrim(out, numberP->value.f);
  return strlen(out);
}



// -----------------------------------------------------------------------------
//
// latLonString - GeoJSON's [lon, lat] as NGSIv2's "lat, lon"; NULL: not a position
//
static CorNode* latLonString(CorNode* pairP, CorAlloc* allocP)
{
  if ((pairP == NULL) || (pairP->type != CorArray) || (pairP->value.head == NULL) || (pairP->value.head->next == NULL))
    return NULL;

  CorNode* lonP = pairP->value.head;
  CorNode* latP = lonP->next;

  if (((lonP->type != CorInt) && (lonP->type != CorFloat)) || ((latP->type != CorInt) && (latP->type != CorFloat)))
    return NULL;

  char* out = corAlloc(allocP, 136);
  int   ix  = numberOut(out, latP);

  out[ix++] = ',';
  out[ix++] = ' ';
  numberOut(&out[ix], lonP);

  return corTreeString(allocP, NULL, out);
}



// -----------------------------------------------------------------------------
//
// v2GeoValueFromLd -
//
CorNode* v2GeoValueFromLd(const char* v2Type, CorNode* valueP, CorAlloc* allocP)
{
  if ((valueP == NULL) || (valueP->type != CorObject))
    return NULL;

  CorNode* typeP        = corTreeLookup(valueP, "type");
  CorNode* coordinatesP = corTreeLookup(valueP, "coordinates");

  if ((typeP == NULL) || (typeP->type != CorString) || (coordinatesP == NULL) || (coordinatesP->type != CorArray))
    return NULL;

  const char* geometry = typeP->value.s;

  if (strcmp(v2Type, "geo:point") == 0)
    return (strcmp(geometry, "Point") == 0) ? latLonString(coordinatesP, allocP) : NULL;

  CorNode* pointsP;

  if ((strcmp(v2Type, "geo:line") == 0) && (strcmp(geometry, "LineString") == 0))
    pointsP = coordinatesP;
  else if (((strcmp(v2Type, "geo:polygon") == 0) || (strcmp(v2Type, "geo:box") == 0)) && (strcmp(geometry, "Polygon") == 0))
    pointsP = coordinatesP->value.head;
  else
    return NULL;

  if ((pointsP == NULL) || (pointsP->type != CorArray))
    return NULL;

  CorNode* outP = corTreeArray(allocP, NULL);
  int      ix   = 0;

  for (CorNode* pairP = pointsP->value.head; pairP != NULL; pairP = pairP->next, ++ix)
  {
    if ((v2Type[4] == 'b') && (ix != 0) && (ix != 2))   // a box: its south-west and north-east corners (v2GeoValueToLd)
      continue;

    CorNode* pointP = latLonString(pairP, allocP);

    if (pointP == NULL)
      return NULL;

    corTreeChildAdd(outP, pointP);
  }

  return outP;
}

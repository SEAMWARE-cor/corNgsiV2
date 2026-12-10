//
// FILE            v2QHarness.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The plugin's translations of NGSIv2's q/mq (v2Q.c) and geo-query (v2Geo.c), run outside the broker - for the test
// vectors that coraine's migration (tools/migrate/v2Q.py) shares with it: coraine's tools/migrate/test/v2QTest.py --c
// runs them through this program and through v2Q.py, and compares both with the vectors (make vectors).
//
// stdin, one case per line, tab-separated:   q <TAB> <q> <TAB> <mq>      (an empty field: none)
//                                            geo <TAB> <georel> <TAB> <geometry> <TAB> <coords>
// stdout, one line per case:                 ok <TAB> <the NGSI-LD q>  |  ok <TAB> <geometry> <TAB> <coordinates> <TAB> <georel>
//                                            error <TAB> <the 400's detail>
//
// The two .c files are included, for their static functions; what they would reach of the broker is stubbed here,
// or never called (linked with unresolved symbols ignored).
//
#include <stdarg.h>                                     // va_list
#include <stdio.h>                                      // printf, vsnprintf, getline
#include <stdlib.h>                                     // malloc
#include <string.h>                                     // strtok_r, strchr

#include "../../src/v2Q.c"                              // v2QTranslate, Out
#include "../../src/v2Geo.c"                            // coordinatesFromV2, georelFromV2



__thread CorRestState   corRestFallback;
__thread CorRestState*  corRestP;
__thread CorNgsild      corNgsildFallback;

static char errorDetail[1024];



char* corAlloc(CorAlloc* kaP, unsigned long long size)
{
  (void) kaP;
  return calloc(1, size + 1);
}



void ldErrorFunction(int status, const char* type, const char* title, const char* fileName, int lineNo, const char* functionName, const char* fmt, ...)
{
  (void) status; (void) type; (void) title; (void) fileName; (void) lineNo; (void) functionName;

  va_list args;
  va_start(args, fmt);
  vsnprintf(errorDetail, sizeof(errorDetail), fmt, args);
  va_end(args);
}



// field - the next tab-separated field of *sP (the line's end: the last one); "" for an empty one
static char* field(char** sP)
{
  char* start = *sP;
  char* tab   = strchr(start, '\t');

  if (tab != NULL)
  {
    *tab = 0;
    *sP  = tab + 1;
  }
  else
    *sP = start + strlen(start);

  return start;
}



static void qCase(char* q, char* mq)
{
  int len = strlen(q) + strlen(mq);
  Out out = { calloc(1, 4 * len + 16), 0 };
  bool ok = true;

  if ((*q != 0) && (*mq != 0)) outChar(&out, '(');
  if ((*q != 0) && (v2QTranslate(&out, q, false) == false)) ok = false;
  if (ok && (*q != 0) && (*mq != 0)) outMem(&out, ");(", 3);
  if (ok && (*mq != 0) && (v2QTranslate(&out, mq, true) == false)) ok = false;
  if (ok && (*q != 0) && (*mq != 0)) outChar(&out, ')');

  if (ok)
    printf("ok\t%.*s\n", out.ix, out.buf);
  else
    printf("error\t%s\n", errorDetail);
}



static void geoCase(char* georel, char* geometry, char* coords)
{
  if ((*georel == 0) || (*geometry == 0) || (*coords == 0))
  {
    printf("error\ta geo-query needs georel, geometry and coords\n");
    return;
  }

  char*       ldRel = georelFromV2(georel);
  const char* ldGeometry;
  char*       ldCoordinates;

  if ((ldRel != NULL) && (coordinatesFromV2(geometry, coords, &ldGeometry, &ldCoordinates) == true))
    printf("ok\t%s\t%s\t%s\n", ldGeometry, ldCoordinates, ldRel);
  else
    printf("error\t%s\n", errorDetail);
}



int main(void)
{
  char*   line = NULL;
  size_t  cap  = 0;
  ssize_t n;

  while ((n = getline(&line, &cap, stdin)) > 0)
  {
    if (line[n - 1] == '\n')
      line[n - 1] = 0;

    char* s    = line;
    char* kind = field(&s);

    errorDetail[0] = 0;

    if (strcmp(kind, "q") == 0)
    {
      char* q  = field(&s);
      char* mq = field(&s);
      qCase(q, mq);
    }
    else if (strcmp(kind, "geo") == 0)
    {
      char* georel   = field(&s);
      char* geometry = field(&s);
      char* coords   = field(&s);
      geoCase(georel, geometry, coords);
    }
    else
      printf("error\tunknown case '%s'\n", kind);

    fflush(stdout);
  }

  return 0;
}

//
// FILE            v2Register.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                     // NULL

#include "corRest/corRest.h"                            // CorRestServiceSimplified, CorVerbGet
#include "corNgsild/ldParams.h"                         // LD_PARAM_*

#include "corNgsild/ldNotifyV2.h"                       // ldNotifyV2Hook

#include "plugin/ApiPlugin.h"                           // ApiPlugin
#include "shared/apiPluginAbi.h"                        // apiPluginAbiBrokerCheck

#include "corNgsild/LdOp.h"                             // LdOpCreateEntity, LdOpDeleteEntity

#include "v2Notify.h"                                   // v2NotifyRender, v2NotifyCustomCheck
#include "v2EntitiesWrite.h"                            // v2PostEntities, v2DeleteEntity, v2PostOpUpdate, v2PostOpNotify
#include "v2EntryPoint.h"                               // v2GetEntryPoint, v2Registrations
#include "v2Subscriptions.h"                            // v2GetSubscriptions, v2PostSubscriptions, ...
#include "v2Entities.h"                                 // v2GetEntities, v2GetEntity, v2GetEntityAttrs, v2GetEntityAttr, v2GetEntityAttrValue
#include "v2Problem.h"                                  // v2ProblemRender
#include "v2Q.h"                                        // v2ParamHook
#include "v2OpQuery.h"                                 // v2PostQuery
#include "v2Types.h"                                    // v2GetTypes, v2GetType



// -----------------------------------------------------------------------------
//
// URL parameters
//
// A parameter NAME has one bit for the whole broker, so the NGSIv2 routes take NGSI-LD's: id, type, idPattern,
// attrs, q, limit, offset and options mean the same in both APIs, and where NGSI-LD's version does more (q, the
// type expressions), the NGSIv2 routes take that too - except q: NGSIv2's Simple Query Language (with mq), unless the
// request asks for NGSI-LD's with the header NGSILD-Features: q (v2Q.c), so the query route has its own param hook. scopeQ is NGSI-LD's scope selection, beside NGSIv2's
// Fiware-ServicePath (strict NGSIv2) - see v2Headers.c.
//
#define V2_QUERY_PARAMS     (LD_PARAM_ID | LD_PARAM_TYPE | LD_PARAM_ID_PATTERN | LD_PARAM_ATTRS | LD_PARAM_Q | LD_PARAM_GEOREL | LD_PARAM_GEOMETRY | LD_PARAM_COORDINATES | LD_PARAM_GEOPROPERTY | LD_PARAM_SCOPE_Q | LD_PARAM_LIMIT | LD_PARAM_OFFSET | LD_PARAM_OPTIONS | LD_PARAM_ORDER_BY)
#define V2_RETRIEVE_PARAMS  (LD_PARAM_TYPE | LD_PARAM_ATTRS | LD_PARAM_SCOPE_Q | LD_PARAM_OPTIONS)
#define V2_ATTR_PARAMS      (LD_PARAM_TYPE | LD_PARAM_SCOPE_Q)
#define V2_TYPES_PARAMS     (LD_PARAM_LIMIT | LD_PARAM_OFFSET | LD_PARAM_OPTIONS)
#define V2_TYPE_PARAMS      (LD_PARAM_OPTIONS)
#define V2_OPQUERY_PARAMS   (LD_PARAM_LIMIT | LD_PARAM_OFFSET | LD_PARAM_OPTIONS | LD_PARAM_ORDER_BY)
#define V2_CREATE_PARAMS    (LD_PARAM_OPTIONS)
#define V2_DELETE_PARAMS    (LD_PARAM_TYPE)
#define V2_UPDATE_PARAMS    (LD_PARAM_TYPE | LD_PARAM_OPTIONS)



// -----------------------------------------------------------------------------
//
// v2Params - NGSIv2's own URL parameters, the ones NGSI-LD has not: mq, coords and metadata
//
// The broker registers a plugin's parameters in corRest's extension field, 64 bits apart from NGSI-LD's: a plugin's
// are taken from bit 0, the broker's own from the top (a bit two tables claim stops the broker at start-up).
// The query route's hook stores them in corNgsild (mq, coords) and v2Q.c / v2Geo.c translate them; metadata chooses
// the metadata shown, in v2EntityFromLd.c.
//
#define V2_PARAM_MQ         (1ULL << 0)
#define V2_PARAM_COORDS     (1ULL << 1)
#define V2_PARAM_METADATA   (1ULL << 2)

static CorRestParam v2Params[] =
{
  { "mq",       V2_PARAM_MQ       },
  { "coords",   V2_PARAM_COORDS   },
  { "metadata", V2_PARAM_METADATA },
  { NULL,       0                 }
};



// -----------------------------------------------------------------------------
//
// v2Services -
//
// The entity id in the path must be a URI (an NGSI-LD Entity id - the NGSIv2 routes serve the same entities),
// so uriAt0: a non-URI id is a 400 before the routine runs. The attribute value route answers text/plain too, and
// negotiates the media type itself (ownAccept). POST /v2/op/query's payload is NGSIv2's, no JSON-LD document
// (plainJsonBody). Every route has the NGSIv2 parameter hook: NGSIv2's options are not NGSI-LD's (v2Options.c). No
// response is a JSON-LD document: compacted by the NGSI-LD render hook, but with no @context - no Link header, no
// inline @context (noLdContext). The /v2/entities routes wait for nothing of their own - the NGSI-LD retrieve and query
// they run on: they may run on the I/O thread that read the request, no worker, when the broker agrees (onIoThread,
// as it does for /ngsi-ld/v1/entities).
//
static CorRestServiceSimplified v2Services[] =
{
  { CorVerbGet, "/v2/entities",                 v2GetEntities,        V2_QUERY_PARAMS,    0, NULL, { .features = { .noLdContext = 1, .onIoThread = 1 } },                                                             v2ProblemRender, v2ParamHook, V2_PARAM_MQ | V2_PARAM_COORDS | V2_PARAM_METADATA },
  { CorVerbGet, "/v2/entities/*",               v2GetEntity,          V2_RETRIEVE_PARAMS, 0, NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .noLdContext = 1, .onIoThread = 1 } },                               v2ProblemRender, v2ParamHook, V2_PARAM_METADATA },
  { CorVerbGet, "/v2/entities/*/attrs",         v2GetEntityAttrs,     V2_RETRIEVE_PARAMS, 0, NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .noLdContext = 1, .onIoThread = 1 } },                               v2ProblemRender, v2ParamHook, V2_PARAM_METADATA },
  { CorVerbGet, "/v2/entities/*/attrs/*",       v2GetEntityAttr,      V2_ATTR_PARAMS,     0, NULL, { .wildcards = { .uriAt0 = 1, .nameAt1 = 1 }, .features = { .noLdContext = 1, .onIoThread = 1 } },                 v2ProblemRender, v2ParamHook, V2_PARAM_METADATA },
  { CorVerbGet, "/v2/entities/*/attrs/*/value", v2GetEntityAttrValue, V2_ATTR_PARAMS,     0, NULL, { .wildcards = { .uriAt0 = 1, .nameAt1 = 1 }, .features = { .ownAccept = 1, .noLdContext = 1, .onIoThread = 1 } }, v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2",                          v2GetEntryPoint,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/registrations",              v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/registrations/*",            v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPost, "/v2/registrations",             v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPost, "/v2/registrations/*",           v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPatch, "/v2/registrations",            v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPatch, "/v2/registrations/*",          v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPut, "/v2/registrations",              v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPut, "/v2/registrations/*",            v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbDelete, "/v2/registrations",           v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbDelete, "/v2/registrations/*",         v2Registrations,      0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/types",                    v2GetTypes,           V2_TYPES_PARAMS,    0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/types/*",                  v2GetType,            V2_TYPE_PARAMS,     0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/subscriptions",            v2GetSubscriptions,   V2_TYPES_PARAMS,    0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbGet, "/v2/subscriptions/*",          v2GetSubscription,    0,                  0, NULL, { .features = { .noLdContext = 1 } },                                                                              v2ProblemRender, v2ParamHook },
  { CorVerbPost, "/v2/op/query",                v2PostQuery,          V2_OPQUERY_PARAMS,  0, NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                                          v2ProblemRender, v2ParamHook },

  //
  // The writes: NGSI-LD's operation is the route's (ldOp) - what the broker checks the request against (authorization,
  // registrations), as for the NGSI-LD route - its NGSIv2 body made NGSI-LD's by the routine (plainJsonBody)
  //
  { CorVerbPost,   "/v2/entities",   v2PostEntities, V2_CREATE_PARAMS, LdOpCreateEntity, NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                v2ProblemRender, v2ParamHook },
  { CorVerbDelete, "/v2/entities/*", v2DeleteEntity, V2_DELETE_PARAMS, LdOpDeleteEntity, NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .noLdContext = 1 } },                    v2ProblemRender, v2ParamHook },
  { CorVerbPost,   "/v2/entities/*/attrs",         v2PostEntityAttrs,    V2_UPDATE_PARAMS, LdOpAppendAttrs,   NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                v2ProblemRender, v2ParamHook },
  { CorVerbPatch,  "/v2/entities/*/attrs",         v2PatchEntityAttrs,   V2_UPDATE_PARAMS, LdOpUpdateAttrs,   NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                v2ProblemRender, v2ParamHook },
  { CorVerbPut,    "/v2/entities/*/attrs",         v2PutEntityAttrs,     V2_UPDATE_PARAMS, LdOpReplaceEntity, NULL, { .wildcards = { .uriAt0 = 1 }, .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                v2ProblemRender, v2ParamHook },
  { CorVerbPut,    "/v2/entities/*/attrs/*",       v2PutEntityAttr,      V2_UPDATE_PARAMS, LdOpReplaceAttr,   NULL, { .wildcards = { .uriAt0 = 1, .nameAt1 = 1 }, .features = { .plainJsonBody = 1, .noLdContext = 1 } },                  v2ProblemRender, v2ParamHook },
  { CorVerbPut,    "/v2/entities/*/attrs/*/value", v2PutEntityAttrValue, V2_UPDATE_PARAMS, LdOpReplaceAttr,   NULL, { .wildcards = { .uriAt0 = 1, .nameAt1 = 1 }, .features = { .plainJsonBody = 1, .textBody = 1, .noLdContext = 1 } },   v2ProblemRender, v2ParamHook },
  { CorVerbPost,   "/v2/op/update",                v2PostOpUpdate,       LD_PARAM_OPTIONS, LdOpBatchUpsert,   NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                                             v2ProblemRender, v2ParamHook },
  { CorVerbPost,   "/v2/op/notify",                v2PostOpNotify,       LD_PARAM_OPTIONS, LdOpBatchUpsert,   NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                                             v2ProblemRender, v2ParamHook },
  { CorVerbPost,   "/v2/subscriptions",            v2PostSubscriptions,  0,                LdOpCreateSubscription, NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                                      v2ProblemRender, v2ParamHook },
  { CorVerbPatch,  "/v2/subscriptions/*",          v2PatchSubscription,  0,                LdOpUpdateSubscription, NULL, { .features = { .plainJsonBody = 1, .noLdContext = 1 } },                                                      v2ProblemRender, v2ParamHook },
  { CorVerbDelete, "/v2/subscriptions/*",          v2DeleteSubscription, 0,                LdOpDeleteSubscription, NULL, { .features = { .noLdContext = 1 } },                                                                          v2ProblemRender, v2ParamHook },
  { CorVerbDelete, "/v2/entities/*/attrs/*",       v2DeleteEntityAttr,   V2_DELETE_PARAMS, LdOpDeleteAttr,    NULL, { .wildcards = { .uriAt0 = 1, .nameAt1 = 1 }, .features = { .noLdContext = 1 } },                                      v2ProblemRender, v2ParamHook }
};



// -----------------------------------------------------------------------------
//
// apiRegister - called by the broker's plugin loader after dlopen; exported, with the interface stamp apiPluginAbi
//
__attribute__((visibility("default"))) void apiRegister(ApiPlugin* pluginP)
{
  apiPluginAbiBrokerCheck();                         // exits on a broker built against another interface

  pluginP->alias        = "ngsiv2";
  pluginP->version      = "0.1.0";
  pluginP->params       = v2Params;
  pluginP->services     = v2Services;
  pluginP->serviceCount = sizeof(v2Services) / sizeof(v2Services[0]);

  //
  // A subscription's notifications in NGSIv2's formats (notification.format x-ngsiv2-*): rendered here (v2Notify.c)
  //
  ldNotifyV2Hook        = v2NotifyRender;
  ldNotifyV2CustomCheck = v2NotifyCustomCheck;   // and custom notifications (notification.endpoint member x-ngsiv2-httpCustom)
  ldSubV2JexlMatch      = v2JexlMatch;           // and subject.condition.jexlExpression (x-ngsiv2-jexlExpression)
}

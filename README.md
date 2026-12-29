# corNgsiV2

An **API plugin** for the coraine NGSI-LD broker: `ngsiv2.so` serves the NGSIv2 API on the broker's
own NGSI-LD entities. One database, two APIs. An entity created through NGSI-LD can be read through
NGSIv2, and an NGSIv2 client keeps working against a broker that also speaks NGSI-LD.

    coraine --apiPlugins ngsiv2 --defaultUserContext <the @context of the NGSIv2 names>

## What it serves today

| Route | NGSIv2 parameters |
|---|---|
| `GET /v2/entities` | `id`, `type`, `idPattern`, `attrs`, `metadata`, `q`, `mq`, `georel`, `geometry`, `coords`, `coordinates`, `geoproperty`, `orderBy`, `scopeQ`, `limit`, `offset`, `options` (`keyValues`, `values`, `unique`, `count`) |
| `GET /v2/entities/{entityId}` | `type`, `attrs`, `metadata`, `scopeQ`, `options` (`keyValues`, `values`, `unique`) |
| `GET /v2/entities/{entityId}/attrs` | `type`, `attrs`, `metadata`, `scopeQ`, `options` (`keyValues`, `values`, `unique`) |
| `GET /v2/entities/{entityId}/attrs/{attrName}` | `type`, `metadata`, `scopeQ` |
| `GET /v2/entities/{entityId}/attrs/{attrName}/value` | `type`, `scopeQ` |
| `GET /v2/types` | `limit`, `offset`, `options` (`values`, `noAttrDetail`, `count`) ([entity types](#entity-types)) |
| `GET /v2/types/{entityType}` | `options` (`noAttrDetail`) |
| `POST /v2/op/query` | payload: `entities` (`id` or `idPattern`, and `type`), `attrs`, `metadata`, `expression` (`q`, `mq`, `georel`, `geometry`, `coords`); URL: `limit`, `offset`, `orderBy`, `options` (`keyValues`, `values`, `unique`, `count`) |
| `POST /v2/entities` | `options` (`keyValues`, `upsert`) |
| `DELETE /v2/entities/{entityId}` | `type` |
| `POST /v2/entities/{entityId}/attrs` | `type`, `options` (`keyValues`, `append`, `overrideMetadata`, `flowControl`, `forcedUpdate`) |
| `PATCH /v2/entities/{entityId}/attrs` | `type`, `options` (`keyValues`, `overrideMetadata`, `flowControl`, `forcedUpdate`) |
| `PUT /v2/entities/{entityId}/attrs` | `type`, `options` (`keyValues`, `flowControl`, `forcedUpdate`) |
| `PUT /v2/entities/{entityId}/attrs/{attrName}` | `type`, `options` (`overrideMetadata`, `flowControl`, `forcedUpdate`) |
| `PUT /v2/entities/{entityId}/attrs/{attrName}/value` | `type`, `options` (`flowControl`, `forcedUpdate`); the value as JSON (an object or an array) or `text/plain` |
| `DELETE /v2/entities/{entityId}/attrs/{attrName}` | `type` |
| `POST /v2/op/update` | payload: `actionType` (`append`, `appendStrict`, `update`, `delete`, `replace`), `entities`; URL: `options` (`keyValues`, `overrideMetadata`, `flowControl`, `forcedUpdate`) |
| `GET /v2` | the entry point: `entities_url`, `types_url`, `subscriptions_url`, `registrations_url` |
| `/v2/registrations`, `/v2/registrations/{registrationId}` | every verb a 501: NGSI-LD's registrations (`/ngsi-ld/v1/csourceRegistrations`) serve the NGSIv2 routes |
| `POST /v2/op/notify` | payload: an NGSIv2 notification (`subscriptionId`, `data`); URL: `options` (`keyValues`) |
| `GET /v2/subscriptions` | `limit` (default 20), `offset`, `options` (`count`) |
| `POST /v2/subscriptions` | payload: `description`, `subject` (`entities`, `condition`), `notification`, `expires`, `status`, `throttling` |
| `GET /v2/subscriptions/{subscriptionId}` | |
| `PATCH /v2/subscriptions/{subscriptionId}` | payload: the members to replace |
| `DELETE /v2/subscriptions/{subscriptionId}` | |

Why it works this way: [doc/decisions.md](doc/decisions.md), the design decisions with their dates; how it
differs from Orion: [doc/differences-from-orion.md](doc/differences-from-orion.md).

Request headers on every route: `Fiware-Service`, `Fiware-ServicePath` and `NGSILD-Features` (below).
`options=skipForwarding` (Orion's), on every route, is NGSI-LD's `local=true`: no Context Source Registration is
considered, so a query, a retrieve or a write is run on the broker's own entities only.
The attribute value route answers `text/plain` too, as NGSIv2 has it: an object or array as JSON or
`text/plain`, whichever the `Accept` header names first (`*/*` is JSON); a string, number, boolean or
null as `text/plain` only (a string in quotes), else 406.

Each route runs the broker's NGSI-LD operation (Query Entities, Retrieve Entity, Create Entity, Append Entity
Attributes, Replace Entity, Delete Attribute, Delete Entity) on the broker's own entities and answers in NGSIv2 form. A write route makes its NGSIv2
body the NGSI-LD one first ([NGSIv2 attributes as NGSI-LD's](#ngsiv2-attributes-as-ngsi-lds)), and the broker
checks the request as it checks the NGSI-LD route (authorization, registrations).
The `/v2/entities` routes are declared `onIoThread` (a corRest route bit): on a store that never waits (`corDB`,
`ramDB`) the broker runs them on the I/O thread that read the request, as it runs `/ngsi-ld/v1/entities`, without
handing them to a worker. The other routes go to a worker, as their NGSI-LD counterparts do.

## NGSIv2 attributes as NGSI-LD's

A written NGSIv2 entity is stored as the NGSI-LD entity the migration makes of an Orion entity (coraine's
`doc/migration.md`), so the two are the same, and each attribute reads back through NGSIv2 as it was written:

| NGSIv2 attribute | NGSI-LD attribute |
|---|---|
| `Number`, `Text`, `Boolean`, `StructuredValue` (or no type: typed by the value) | Property |
| `Relationship`, its value a URI | Relationship, `object` the URI |
| `Relationship`, its value an array of URIs | ListRelationship, `objectList` the URIs |
| `Relationship`, any other value | Property, `valueType` `Relationship` |
| `DateTime` | TemporalProperty, `dateTimeValue` |
| `geo:point`, `geo:line`, `geo:polygon`, `geo:box` (`"lat, lon"` points) | GeoProperty, GeoJSON (`[lon, lat]`): Point, LineString, Polygon (closed if it is not), Polygon (the box's four corners) |
| `geo:json` | GeoProperty, as it is |
| a value null, holding an empty array anywhere, or an array of one | JsonProperty, `json` the value as it is (NGSI-LD takes neither null nor an empty array as a Property value, and its array of one is the element) |
| metadata | Sub-Attributes, converted the same way (a metadata is never a Relationship) |
| metadata `observedAt` (a string) | `observedAt` |
| metadata `unitCode`: a string, on an attribute stored as a Property | `unitCode` |
| metadata `unitCode`: on any other attribute (NGSI-LD gives only a Property and a ListProperty a `unitCode`), or a value no string | the Sub-Attribute `https://uri.fiware.org/ns/v2#unitCode` |
| the builtin attribute `dateExpires` | the entity's `expiresAt` |
| no entity type | type `Thing` |

An NGSIv2 type the NGSI-LD attribute does not give back by its form - an application's own (`Temperature`),
`Text` on a null value, `geo:point` - is the attribute's `valueType`. Reading, the plugin types an attribute
without `valueType` by its form: a Property or JsonProperty by its value (`Number`, `Text`, `Boolean`,
`StructuredValue`, `None`), a Relationship or ListRelationship `Relationship`, a TemporalProperty `DateTime`, a
GeoProperty `geo:json`; a GeoProperty whose `valueType` is `geo:point`, `geo:line`, `geo:polygon` or `geo:box`
shows its GeoJSON as that type's `"lat, lon"` points.

`POST /v2/entities` answers 201 with `Location: /v2/entities/{id}?type={type}`. An entity that exists is a 422
(`Already Exists`), or, with `options=upsert`, its attributes are written as `POST /v2/entities/{entityId}/attrs`
writes them (the metadata an attribute does not name kept) - and the answer is 204. `Fiware-Service` names the tenant, created if it does not exist;
`Fiware-ServicePath` the entity's Scope: one path, no `#` (the root `/`, or none, is no Scope).

`DELETE /v2/entities/{entityId}` deletes the entity in the tenant and, with a `Fiware-ServicePath` other than
`/#`, only when it is in that path: else 404.

The attribute routes write an entity that exists, in the tenant and, with a `Fiware-ServicePath` other than `/#`,
in that path (else 404):

- `POST /attrs` updates the attributes it names that the entity has and appends the others. With `options=append`
  it only appends: an attribute the entity has is the error, after the others are appended - 422 `PartialUpdate`,
  or 422 `Unprocessable` when none was (`one or more of the attributes in the request already exist: E - [ A ]`,
  `E/T` when the request has `?type`).
- `PATCH /attrs` updates the attributes it names; one the entity has not is the error, the same way
  (`do not exist: E - [ A ]`).
- `PUT /attrs` replaces every attribute: NGSI-LD's Replace Entity, the entity's type and Scope kept.
- `PUT /attrs/{attrName}` replaces the attribute; `PUT /attrs/{attrName}/value` its value, the attribute's NGSIv2 type
  and metadata kept. The value as `text/plain` is read as NGSIv2 reads it: `"..."` a string, `true`/`false` a boolean
  (also capitalized or upper case), `null`, a number; anything else is a 400. An attribute the entity has not is
  404 `The entity does not have such an attribute`.
- `DELETE /attrs/{attrName}`: NGSI-LD's Delete Attribute; the same 404.

`POST /v2/op/update` runs each entity of `entities`, in order, as the single-entity request its `actionType` stands
for: `append` - `POST /v2/entities`, or `POST /attrs` when the entity exists; `appendStrict` - the same with
`options=append`; `update` - `PATCH /attrs`; `replace` - `PUT /attrs`; `delete` - `DELETE /v2/entities/{entityId}`
for an entity with no attributes, else `DELETE /attrs/{attrName}` for each (their values do not matter). An entity's
`type` selects as `?type` does. Every entity is checked first: a 400 writes nothing. An entity that fails does not
stop the others; the failures are named together - `do not exist: E1/T - [ A ], E2/T [entity itself]` (the type only
if the request gives it), for `appendStrict` `one or more of the attributes in the request already exist: ...` -
with 422 `PartialUpdate` when some of the request was written, 404 `NotFound` when nothing was and no entity exists,
else 422 `Unprocessable`. Success is 204. A request of updates only, or of appends only (`append`, `appendStrict`),
that names each entity once runs as one NGSI-LD Batch Entity Update - or Batch Entity Upsert with `?options=update`,
which creates the entities that are not there - when the broker has no registration: one read and one write of all
its entities, each classified on the entity that read gave as its single-entity request would be, with the same
answer. An entity named twice is run in order, the second on what the first left.

`POST /v2/op/notify` takes an NGSIv2 notification, `{ "subscriptionId", "data": [ ... ] }` (normalized, or keyValues
with `options=keyValues`), as another broker's subscription sends it to this one: the broker keeps a copy of the other
one's entities. Each entity of `data` is upserted as `POST /v2/op/update` with `append` does it - created, or its
attributes added and overwritten, the attributes the notification has not kept (a subscription with `attrs` or
`onlyChangedAttrs` sends some of them). An entity whose builtin attribute `alterationType` is `entityDelete` is
deleted; one already gone is no failure. The builtin attributes (`dateCreated`, `dateModified`, `alterationType`) and
metadata (`dateCreated`, `dateModified`, `previousValue`, `actionType`) of the notification are not written.
`subscriptionId` is not used. Success is 200. A subscription's `normalized` and `keyValues` bodies are the ones it
takes: the simplified formats have no `data`, and `values` no names.

An update keeps the metadata of an attribute that it does not name (NGSIv2's metadata update semantics); with
`options=overrideMetadata` the attribute's metadata are those of the request. To do so, and to tell which attributes
exist, an update looks at the entity as stored and then writes each attribute whole, by NGSI-LD's Append Entity
Attributes - two concurrent updates of one attribute leave the last one written, as in Orion. The entity it looks at
is the one Append Entity Attributes reads: the routine hands it to the plugin before writing
(`corNgsild.attrsAppendHook`), one read and one write for PATCH and POST `/attrs`, PUT `/attrs/{attrName}` and
`.../value`. With a registration in the broker an update first retrieves the entity by NGSI-LD's Retrieve Entity
(projected on the attributes it names), which asks the registrations too, and then writes. `dateExpires` in an update is the entity's `expiresAt`. `id` or `type` in the body is a 400.
`options=flowControl` (Orion's back-pressure on updates) is taken and changes nothing: an update is answered when it
is written.

`options=forcedUpdate` makes the request's updates notify as changes, whatever they changed: a subscription for
changes only (`alterationTypes` `entityChange`, the default) is notified of an update that wrote the same values,
`alterationType` `entityChange`, and `onlyChangedAttrs` keeps the attributes the update wrote.

## /v2/subscriptions

An NGSIv2 subscription is stored as an NGSI-LD Subscription that notifies in an NGSIv2 format (below); the routes
convert it both ways and run NGSI-LD's subscription operations. `POST` answers 201 with
`Location: /v2/subscriptions/{subscriptionId}`, the id the broker gave (`<8 hex>:<4 digits>`); the NGSI-LD
Subscription's id is `urn:ngsi-ld:Subscription:{subscriptionId}`. `GET /v2/subscriptions` lists every subscription
of the tenant that notifies in an NGSIv2 format, whichever API created it; one in an NGSI-LD format is a 404 here.
`PATCH` replaces the members it gives: `subject` the entities and the whole condition, `notification` the whole
notification; 204. `DELETE` 204.

| NGSIv2 | NGSI-LD Subscription |
|---|---|
| `subject.entities[]`: `id`, `idPattern`, `type`, `typePattern` | `entities[]`: `id`, `idPattern`, `type`, `x-ngsiv2-typePattern`; no type (or `typePattern` `.*`): `type` `"*"` |
| `subject.condition.attrs` | `watchedAttributes` |
| `expression.q`, `expression.mq` | one NGSI-LD `q` (as `GET /v2/entities` translates them); with `NGSILD-Features: q` the q as it is, and `mq` a 400 |
| `expression.georel`, `geometry`, `coords` | `geoQ` (`geoproperty` `"*"`: the entity's geo attribute, whatever its name) |
| `alterationTypes`, `notifyOnMetadataChange` | `notificationTrigger`, `x-ngsiv2-notifyOn` ([Which updates notify](#which-updates-notify)) |
| `condition.jexlExpression` | `x-ngsiv2-jexlExpression`: an entity is notified only if the expression is `true` for it - with `expression`, both; the macros' JEXL and context (`id`, `type`, `service`, `servicePath`, `authToken`, the attributes' values, `metadata`), over the entity as stored after the change; a JEXL that fails is `null`, no notification |
| `Fiware-ServicePath` | `/`: `!scope` added to `q`; `/a`, `/a/b`, ...: `scopeQ`; `/#` or none: nothing |
| `notification.http` (`url`, `timeout`) | `notification.endpoint` (`uri`, `timeout`) |
| `notification.httpCustom` | `endpoint.uri` and `endpoint.x-ngsiv2-httpCustom`; a `url` with macros goes in the template, the uri is its `scheme://host/` |
| `notification.mqtt` (`url`, `topic`, `qos`, `retain`, `user`, `passwd`) | `endpoint.uri` `mqtt[s]://[user[:passwd]@]host:port/<topic>`, `notifierInfo` `MQTT-QoS`, `MQTT-Version` `mqtt3.1.1`, and for `retain` true `MQTT-Retain` `true` (an extension key of the MQTT bridge) |
| `notification.mqttCustom` (the same, and `payload`, `json`, `ngsi`) | the same endpoint, its uri's topic the topic up to its first macro, and `endpoint.x-ngsiv2-mqttCustom`: `topic` and the payload template - each notification is published to the topic rendered for its entity |
| `notification.kafka` (`url`, `topic`, `key`, `user`, `passwd`, `saslMechanism`, `securityProtocol`) | `endpoint.uri` `kafka://host:port[,host:port]/<topic>`, `notifierInfo` `Kafka-Key`, `Kafka-User`, `Kafka-Password`, `Kafka-SASL-Mechanism`, `Kafka-Security-Protocol` (`SASL_SSL` when not given). Needs `--bridges kafka` |
| `notification.kafkaCustom` (the same, and `headers`, `payload`, `json`, `ngsi`) | the same endpoint, its uri's topic the topic up to its first macro (`_` when it starts with one), and `endpoint.x-ngsiv2-kafkaCustom`: `topic`, `key`, `headers` and the payload template, rendered for each notification |
| `attrs`, `exceptAttrs` | `notification.attributes`, `notification.omit` |
| `attrsFormat` (default `normalized`) | `notification.format` `x-ngsiv2-<attrsFormat>` |
| `metadata`, `onlyChangedAttrs`, `covered` | `x-ngsiv2-metadata`, `x-ngsiv2-onlyChangedAttrs`, `x-ngsiv2-covered` |
| `maxFailsLimit` | `x-ngsiv2-maxFailsLimit` |
| `expires`, `throttling` | `expiresAt`, `throttling` (`0`: none) |
| `status` `inactive`, `oneshot` | `isActive` false, `oneshot` true |

`GET` converts back: `status` is `active`, `inactive` (NGSI-LD's `paused` or `stopped`), `oneshot` or `expired`; the
`q` without the service path's `!scope`; `coords` as `lat,lon` pairs separated by `;` (a `geo:box` was stored as its
polygon and reads as one); an MQTT or Kafka password as `*****`; `alterationTypes` left out when they are the default
(`entityCreate`, `entityChange`); `timesSent`, `lastNotification`, `lastSuccess`, `lastFailure` as the broker counts
them.

## Notifications in NGSIv2's formats

An NGSIv2 subscription is an NGSI-LD Subscription whose `notification.format` is one of NGSIv2's attrsFormats,
prefixed `x-ngsiv2-`. The broker matches it as any other; the plugin renders what it sends:

| `notification.format` | Body |
|---|---|
| `x-ngsiv2-normalized` | `{ "subscriptionId", "data": [ ... ] }`, each entity as `GET /v2/entities` gives it |
| `x-ngsiv2-keyValues` | the same, each entity as with `options=keyValues` |
| `x-ngsiv2-values` | the same, each entity the array of its attribute values (`options=values`), in the order of `notification.attributes` |
| `x-ngsiv2-simplifiedNormalized` | the entity alone, one notification per entity |
| `x-ngsiv2-simplifiedKeyValues` | the entity alone, keyValues, one notification per entity |

`subscriptionId` is NGSIv2's: the subscription's id without its `urn:ngsi-ld:Subscription:` (a subscription migrated
from Orion, `urn:ngsi-ld:Subscription:<its hex>`, notifies its hex as Orion did); an id with no such prefix is given
whole. A subscription in an NGSI-LD format notifies the id as it is.

    POST /ngsi-ld/v1/subscriptions
    { "type": "Subscription", "entities": [ { "type": "Room" } ],
      "notification": { "format": "x-ngsiv2-normalized", "endpoint": { "uri": "http://receiver:8080/notify" } } }

The names are compacted with the broker's default user @context (`--defaultUserContext`), as `GET /v2` compacts
them, whatever `jsonldContext` the subscription has. A notification is `application/json` and carries
`Ngsiv2-AttrsFormat` (the attrsFormat), `Fiware-Service` (the tenant; none on the default tenant) and
`Fiware-ServicePath` (the entities' Scope, `/` for an entity with none; several comma-separated; over Kafka, where
the case of a header's name matters, `Fiware-Servicepath`, as Orion writes it), none of NGSI-LD's
headers (`Link`, `NGSILD-Tenant`, `Ngsild-Attribute-Format`).

Refused (400): another `x-ngsiv2-` name, `showChanges` true, an `endpoint.accept` other than `application/json` -
and any of the formats on a broker without the plugin. A subscription stored with one, on a broker started without
the plugin, notifies nothing: each notification counts as failed.

### Custom notifications

NGSIv2's `httpCustom` is the endpoint member `x-ngsiv2-httpCustom`, with one of the formats above. Its template is
kept as it was sent - a core term typed `@json`, its names never expanded - and filled in for each entity notified
(one notification per entity):

| Member | |
|---|---|
| `url` | where to send (`http://` or `https://`); else the endpoint's `uri` |
| `qs` | URL parameters, added to the URL; one that comes out empty is not sent |
| `headers` | request headers, over NGSIv2's own; one that comes out empty is not sent; a `Content-Type` is the body's |
| `method` | `GET`, `PUT`, `POST` (the default), `DELETE`, `PATCH`, `HEAD`, `OPTIONS` |
| `payload` | the body, a text: `text/plain`, `Ngsiv2-AttrsFormat: custom`; `null`: no body (and no `Content-Type`) |
| `json` | the body, JSON: `application/json`, `Ngsiv2-AttrsFormat: custom`; a string that is one macro and nothing else becomes its value as it is (a number stays a number, `null` for an attribute the entity has not) |
| `ngsi` | `id`, `type` and attributes (`value`, `type`, `metadata`) put over the entity; the notification is then the format's |
| `timeout` | milliseconds, over the endpoint's `timeout` |

`payload`, `json` and `ngsi` are one of them; none of them: the format's notification. The macros, in `url`, `qs`
and `headers` values, `payload`, and the strings of `json` and `ngsi` (and an MQTT or Kafka custom notification's `topic`, a Kafka one's `key`),
are `${<JEXL expression>}`. Its identifiers: `id`, `type`, `service`, `servicePath`, `authToken` (none: empty),
each attribute (its value), and `metadata` (`metadata.<attribute>.<metadata>`: a metadata's value; previousValue
too, when the subscription's `metadata` names it) - of the whole entity, whatever `attrs`, `metadata` and
`onlyChangedAttrs` leave in the notification. A macro that is one name the context has is that value - an
attribute named `temperature-basic` too. In a text, a string as it is, any other value as JSON, nothing for an
undefined one.

`contextReferences` (in `httpCustom`, `mqttCustom` and `kafkaCustom`): an array of `{ "id": ..., "type": ... }`, two non-empty
strings, macros in both - evaluated on the entity notified, without `contextReferences`. Each notification reads
the entities they name (the broker's local store, the notification's tenant; `ldNotifyEntityRead`), and the macros'
context gets `contextReferences`: an array, an item per reference in its order - the entity, keyValues (`id`, `type`,
each attribute's value), or `null` when there is no entity of that id and type in the service path of the entity
notified, or a macro gives nothing. `${contextReferences[0].temperature}`. It is over an attribute of that name.

JEXL (src/v2Jexl.c, in the plugin): number, string, `true` / `false` / `null`, array and object literals; members
(`a.b`, `a['b']`, `a[0]`); `!` and `-`; `^`, `*`, `/`, `//`, `%`, `+` (a string concatenates), `-`, `==`, `!=`,
`<`, `<=`, `>`, `>=`, `in`, `&&`, `||` (they give an operand, as in JavaScript); `a ? b : c`; and Orion's
transformations, `value|name` or `value|name(arguments)`: `uppercase`, `lowercase`, `split`, `indexOf`, `len`,
`trim`, `substring`, `includes`, `isNaN`, `parseInt`, `parseFloat`, `typeOf`, `toString`, `toJson`, `floor`,
`ceil`, `round`, `toFixed`, `log`, `log10`, `log2`, `sqrt`, `replaceStr`, `replaceRegex`, `matchRegex`, `mapper`,
`nMapper`, `thMapper`, `values`, `keys`, `arrSum`, `arrAvg`, `arrMax`, `arrMin`, `arrMed`, `arrSort`,
`arrReverse`, `now`, `toIsoString`, `getTime`. A failure is `null`: a syntax error, an unknown transformation, an
operation on an undefined identifier (`||`, `&&`, `?:` and `!=` take one: it is falsy, and `!= null` is false).

Limits: 100 expressions, and signs, inside each other; 16 MiB for the evaluation of one expression and for one text; 32 MiB for an
entity's notification and 256 MiB for all those of a request; a regular expression of 100 nested parentheses and 10000 characters, its
`{n}` written out. Beyond them a macro is `null`, or undefined (nothing, in a text). A control character that a macro gives is a space in
a header's value and percent-encoded in the url, and so is a space in the url.

An `ngsi` template's attributes are evaluated in order of their metadata `evalPriority` (1, first, to 100000, the
default; ties by name). The value of one the entity has not is then an identifier of those after it; one the entity
has keeps the entity's value in the context, as Orion's documented examples give. `id` and `type` last.
`evalPriority` is not notified; an attribute the template gives no `metadata` is notified with `"metadata": {}`.

    "endpoint": { "uri": "http://receiver:8080/notify",
                  "x-ngsiv2-httpCustom": { "url": "http://receiver:8080/rooms/${id}", "method": "PUT",
                                           "headers": { "X-Room": "${name}" },
                                           "json": { "room": "${id}", "t": "${temperature}" } } }

Refused (400): an unknown member, a wrong type, a header whose name is none (RFC 9110 5.6.2), two of `payload` / `json` / `ngsi`, a format that is not NGSIv2's,
a broker without the plugin.

### Type patterns

NGSIv2's `typePattern` is the `entities[]` member `x-ngsiv2-typePattern`, in place of `type`: a regular expression
(POSIX extended) on the entity type, matched against the type as the subscription's `jsonldContext` names it - the
names NGSIv2 shows when that is the default user @context. Like `idPattern`, it is not anchored (`^Room$` for
`Room` alone). It needs no plugin and any notification format; on-change and periodic subscriptions both honour it.

    "entities": [ { "idPattern": ".*", "x-ngsiv2-typePattern": "^Room" } ]

Refused (400): `type` beside it, an empty string or not a string, an expression that does not compile. A selector
with it is not forwarded to Context Sources (registrations name types, not patterns).

### Which updates notify

NGSI-LD notifies every update of a watched attribute, a value written again included. NGSIv2's `alterationTypes`
`entityChange` notifies only the updates that changed something: the Subscription member `x-ngsiv2-notifyOn`.

| `x-ngsiv2-notifyOn` | An update notifies when it changed an attribute's | NGSIv2 |
|---|---|---|
| absent | - (every update notifies) | `entityUpdate` |
| `"change"` | value, type or a sub-attribute | `entityChange`, `notifyOnMetadataChange` true |
| `"valueChange"` | value | `entityChange`, `notifyOnMetadataChange` false |

    "notificationTrigger": [ "entityCreated", "entityUpdated" ],
    "x-ngsiv2-notifyOn": "change"

The times the broker keeps (`createdAt`, `modifiedAt`) are no change. An attribute created or deleted, or a dataset
instance added or removed, is a value change. With `watchedAttributes`, the change must be one of a watched attribute.
Only updates are filtered: creates and deletes notify as `notificationTrigger` says. PATCH it to `urn:ngsi-ld:null` to
remove it. Refused (400): anything but `"change"` or `"valueChange"`. It needs no plugin and any notification format.

NGSIv2's `alterationTypes` in NGSI-LD: `entityCreate` is `entityCreated`, `entityDelete` `entityDeleted`, `entityUpdate`
`entityUpdated` (it wins over `entityChange`: every update), `entityChange` `entityUpdated` with `x-ngsiv2-notifyOn`;
none (NGSIv2's default: create and change) `entityCreated` and `entityUpdated` with `x-ngsiv2-notifyOn` `"change"`.

### Only the changed attributes

NGSI-LD's notification of an update carries the whole entity (within `notification.attributes`). NGSIv2's
`onlyChangedAttrs` is the notification member `x-ngsiv2-onlyChangedAttrs`: `true` - only the attributes the update
wrote.

    "notification": {
      "format": "x-ngsiv2-normalized",
      "x-ngsiv2-onlyChangedAttrs": true,
      "endpoint": { "uri": "http://receiver:8080/notify" }
    }

Within `notification.attributes`, an update that wrote nothing of them still notifies, with `id` and `type` alone. With
`x-ngsiv2-notifyOn`, only the attributes whose change reached its level ([Which updates notify](#which-updates-notify)):
with `"valueChange"`, an attribute written again with the same value is left out. A create, a delete and a throttled
notification carry the whole entity. Refused (400): anything but a boolean. It needs no plugin and any notification
format.

### Covered attributes

NGSIv2's `covered` is the notification member `x-ngsiv2-covered`: `true` - each attribute of `notification.attributes`
the entity has not is in the notification all the same, null: `{"type": "None", "value": null, "metadata": {}}`, in
keyValues `null`. `x-ngsiv2-values` has it null in its place without it.

    "notification": {
      "format": "x-ngsiv2-normalized",
      "attributes": [ "temperature", "humidity" ],
      "x-ngsiv2-covered": true,
      "endpoint": { "uri": "http://receiver:8080/notify" }
    }

Refused (400): anything but a boolean; and `true` with an NGSI-LD format (NGSI-LD has no null attribute), without
`notification.attributes`, or with `x-ngsiv2-onlyChangedAttrs` (that leaves out attributes the entity has: null would say
it has not).

### Builtin attributes

`notification.attrs` (`notification.attributes`) naming a builtin attribute shows it, also with `onlyChangedAttrs`:

| Name | The attribute |
|---|---|
| `dateCreated`, `dateModified`, `dateExpires` | the entity's `createdAt`, `modifiedAt`, `expiresAt` (`DateTime`, three decimals) |
| `servicePath` | the entity's Scope, `/` with none (`Text`) |
| `alterationType` | the kind of change (`Text`): `entityCreate`; `entityChange` - an update that changed a value, a type or a sub-attribute; `entityUpdate` - an update that changed nothing (written again); `entityDelete` |
| `dateDeleted` | an entity deleted: the deletion's time (`DateTime`, three decimals; NGSI-LD's `deletedAt`) - an extension, [Deletions](#deletions) |

`attrs` naming builtin attributes only gives the entity's id and type and those; `*` beside them (an extension,
[Deletions](#deletions)) every attribute too. An entity deleted is notified as it was before the delete, its
attributes as `attrs` chooses them.

### Metadata

NGSIv2's `notification.metadata` is the notification member `x-ngsiv2-metadata`: the metadata the notification
shows, as the URL parameter `metadata` of `GET /v2` chooses them - by name, `*` every one. Without it, every metadata
but the builtin ones. The builtin ones are shown only when named:

| Name | The metadata |
|---|---|
| `dateCreated`, `dateModified` | the attribute's `createdAt`, `modifiedAt` (`DateTime`, three decimals) |
| `dateDeleted` | an attribute deleted: the deletion's time (`DateTime`, three decimals) - an extension, [Deletions](#deletions) |
| `previousValue` | the attribute's value before the change, typed as the attribute was; on an attribute the change wrote that had one (not on one created) |
| `actionType` | how the change wrote the attribute (`Text`): `append` created (every attribute of an entity created), `update` written, `delete` deleted (every attribute of an entity deleted); on an attribute the change did not write, none |

    "notification": {
      "format": "x-ngsiv2-normalized",
      "x-ngsiv2-metadata": [ "accuracy", "previousValue", "actionType" ],
      "endpoint": { "uri": "http://receiver:8080/notify" }
    }

A name is expanded with the broker's default user @context, as an NGSIv2 request's. The keyValues and values formats
show no metadata. A notification with no change report (a throttled one: the entity as it is then) has no `actionType`
and no `previousValue`. `showChanges` stays refused with an NGSIv2 format: `previousValue` is how NGSIv2 asks for it.
Refused (400): anything but an array of non-empty strings; an NGSI-LD format.

### Deletions

Extensions, for a subscriber that keeps a history (every change, every deletion, and when) with one subscription:

- **`*` in `notification.attrs`** is every attribute, beside the builtin attributes it names:
  `"attrs": [ "*", "alterationType", "dateModified", "dateDeleted" ]`. As `GET /v2/entities` takes `attrs=*,dateModified`.
  `*` with `covered` is a 400 (covered names the attributes it covers); in `exceptAttrs` or `subject.condition.attrs`
  a 400.
- **`dateDeleted`, a builtin attribute**: in the notification of an entity deleted (`alterationType` `entityDelete`),
  the deletion's time - NGSI-LD's `deletedAt`. Shown when `notification.attrs` names it, as `alterationType` is.
- **`dateDeleted`, a builtin metadata**: on an attribute deleted, the deletion's time. Shown when
  `notification.metadata` names it, as `dateModified` is (not with `*` alone).
- **A deleted attribute's value is `null`** (type `None`): NGSI-LD's deletion marker `"urn:ngsi-ld:null"` (a
  LanguageProperty's `{"@none": "urn:ngsi-ld:null"}`) is not shown. The metadata `actionType` `delete` tells it from
  an attribute set to `null`. In keyValues the attribute is `null`, nothing to tell them apart.

    "subject": { "entities": [ { "idPattern": ".*" } ],
                 "condition": { "alterationTypes": [ "entityCreate", "entityChange", "entityDelete" ] } },
    "notification": { "http": { "url": "http://history:8080/notify" },
                      "attrs": [ "*", "alterationType", "dateModified", "dateDeleted" ],
                      "metadata": [ "actionType", "dateDeleted" ] }

An attribute deleted:

    "speed": { "type": "None", "value": null,
               "metadata": { "actionType": { "type": "Text", "value": "delete" },
                             "dateDeleted": { "type": "DateTime", "value": "2026-12-21T20:11:34.203Z" } } }

An entity deleted: its attributes as they were, each with `actionType` `delete`, `alterationType` `entityDelete`, and
`"dateDeleted": { "type": "DateTime", "value": ... }`. Its attributes carry no metadata `dateDeleted`: the entity's is
the time.

`POST /v2/op/notify` takes these notifications: an attribute notified with `actionType` `delete` is deleted on this
broker, as an entity notified with `alterationType` `entityDelete` is ([doc/differences-from-orion.md](doc/differences-from-orion.md)).

The names of `notification.attrs`, `notification.exceptAttrs` and `subject.condition.attrs` are checked before the
subscription is made, as NGSI-LD checks an attribute's name ([Names](doc/differences-from-orion.md#names)): one it
refuses is a 400, nothing stored.

### Stopped after failed notifications

NGSIv2's `maxFailsLimit` is the Subscription member `x-ngsiv2-maxFailsLimit`: so many failed notifications in a row
stop the subscription. It is then `isActive` false and `status` `"stopped"` - not `"paused"`: the broker stopped it,
not its owner - and stays so, stored, until a PATCH sets `isActive` true. A notification delivered starts the count
again; the count is the broker's run's (a restart starts it at 0). `endpoint.cooldown` decides how soon after a failure
the next notification is tried (30 s by default): the updates in between are not notified, and not counted.

    "x-ngsiv2-maxFailsLimit": 5

Refused (400): anything but an integer greater than 0; with `timeInterval`; on a Context Source subscription. It needs
no plugin and any notification format.

### Notified once

NGSIv2's `status` `"oneshot"` is the Subscription member `oneshot` (coraine's NGSI-LD, no plugin needed): `true`
notifies once, then the subscription is paused - `isActive` false, `status` `"paused"`, stored - until a PATCH sets
`isActive` true, for one more. Of matching updates at the same time, one notifies; the notification is the one whether
it is delivered or not, as Orion's.

    "oneshot": true

Refused (400): anything but a boolean; `true` with `timeInterval`; on a Context Source subscription.

## History

A broker started with a temporal store (`--troe corDB`, `mongoc`, `timescale` or `ramDB`) keeps the history of every
entity written through `/v2`: no subscription, no Cygnus, no QuantumLeap. Each NGSIv2 write runs the NGSI-LD
operation, and the NGSI-LD operation records the change - a new value is an instance of the attribute, a deleted
attribute an instance whose value is `"urn:ngsi-ld:null"`, a deleted entity its `deletedAt`.

The history is read with NGSI-LD's temporal API, `/ngsi-ld/v1/temporal/entities`; no NGSIv2 route serves it.
The NGSIv2 request's pieces, there:

| NGSIv2 | NGSI-LD temporal API |
|---|---|
| the entity id, the type, the attribute names | the same: names are compacted with the broker's default user @context, as `GET /v2` compacts them, so no `Link` header is needed |
| `Fiware-Service: acme` | `NGSILD-Tenant: acme` |
| `Fiware-ServicePath: /floor1` | `scopeQ=/floor1` (`/floor1/#`: the path and those below it) |
| metadata `observedAt` (`DateTime`) | the instance's `observedAt` - the default time axis, `timeproperty=observedAt` |
| when the broker got the value (STH's `recvTime`) | `timeproperty=modifiedAt` |

    curl 'localhost:1026/ngsi-ld/v1/temporal/entities/urn:ngsi-ld:Room:R1?options=temporalValues' \
         -H 'NGSILD-Tenant: acme'

    {"id": "urn:ngsi-ld:Room:R1", "type": "Room",
     "temperature": {"type": "Property", "values": [[21, "2026-12-22T10:00:00Z"], [22, "2026-12-22T10:05:00Z"]]},
     "scope": {"type": "Property", "values": [["/floor1", null]]}}

    curl -G 'localhost:1026/ngsi-ld/v1/temporal/entities' -H 'NGSILD-Tenant: acme' \
         --data-urlencode type=Room --data-urlencode scopeQ=/floor1 \
         --data-urlencode timerel=after --data-urlencode timeAt=2026-12-22T00:00:00Z \
         --data-urlencode options=temporalValues

`lastN`, `timerel` (`before`, `after`, `between`), `aggrMethods` with `aggrPeriodDuration`, `attrs` and `q` work
as for any NGSI-LD entity. The Scope is part of the temporal representation (TS 104 175 § 5.2.7).

**The observation time.** An attribute written with the metadata `observedAt` (a `DateTime`, ISO 8601) gives its
instance that time; one written without it has none, and `timeproperty=observedAt` shows `null` for it (use
`timeproperty=modifiedAt`). An update keeps the metadata it does not name, as Orion's does: an attribute updated
without `observedAt`, after a write with it, keeps the earlier `observedAt`, and its new instance carries that time.
A device that sends its time sends `observedAt` with each update; `options=overrideMetadata` drops it. The metadata
`TimeInstant` (the IoT agents') is an ordinary metadata - a Sub-Attribute in the history, not its time axis - and an
attribute such as the Smart Data Models' `dateObserved` is an attribute of its own.

## Entity types

`GET /v2/types` and `GET /v2/types/{entityType}` give each entity type with its entity count and its attributes,
each attribute with the NGSIv2 attribute types its values have (sorted; `options=noAttrDetail`: `"types": []`). An
NGSIv2 attribute type is a value's - its `valueType`, or what its JSON value is - so the plugin aggregates the
entities themselves: NGSI-LD's Query Entities (the routine `GET /v2/entities` runs), local, a page of 1000 at a time,
the `Fiware-ServicePath` its scope selection as in `GET /v2/entities`; each entity made NGSIv2 as `GET /v2/entities`
makes it. Every request reads every entity of the types it lists, in its service path - as Orion's aggregation reads
every entity of the service path. `options=values` with no service path (or `/#`) is the type names alone, from the
store's type aggregation (NGSI-LD's Retrieve Available Entity Types): no entity read. A type no entity has (in the
service path): 404 `Entity type not found`.

## How NGSI-LD is shown as NGSIv2

How this differs from Orion's NGSIv2, and what it adds: [doc/differences-from-orion.md](doc/differences-from-orion.md).


- **Names**: an NGSIv2 request carries no `@context`. Its names are expanded, and the answer's
  names compacted, with the broker's default user `@context` (`--defaultUserContext`).
- **Entity id**: must be a URI, because it is an NGSI-LD entity id. A non-URI id is a 400.
- **Entity type**: one type; an entity with several shows the first.
- **Attribute type**: the attribute's `valueType` when it has one. Without one, a Property is typed by
  its value: `Number`, `Text`, `Boolean`, `StructuredValue`, `None`, and `DateTime`, `Date` or `Time` for
  an NGSI-LD typed value. A TemporalProperty is `DateTime`, `Date` or `Time` by its key, its value the time;
  `q` and `orderBy` compare it as a time. A JsonProperty is typed by its `json` as a Property by its value
  (`None` for null, `StructuredValue` for an array or object, ...), its value the `json`. A GeoProperty is `geo:json`, and every other attribute type keeps its NGSI-LD name
  (`Relationship`, `LanguageProperty`, ...).
- **Attribute value**: whatever member held the value: `value`, `object`, `languageMap`, `valueList`, ...
- **Metadata**: the sub-attributes, each shown the same way, and `observedAt` (`DateTime`) and
  `unitCode` (`Text`). The sub-attribute `https://uri.fiware.org/ns/v2#unitCode` is the metadata `unitCode` too;
  `mq=attr.unitCode...` selects on either form.
- **Instances** of an attribute: NGSIv2 has no `datasetId` - only the default instance (none) is shown. An attribute
  with no default instance, only instances with a `datasetId`, is not shown (`/attrs/{attrName}`: 404). `q` and `mq`
  see the default instance only, too: such an attribute is not there (`q=humidity` does not match, `q=!humidity`
  does), and a value on a `datasetId` instance matches nothing. NGSI-LD's own routes see every instance.
- **`attrs`** only chooses the attributes shown (NGSI-LD's `pick`): an entity with none of them is shown with
  its id and type. `*` is every attribute.
- **Builtin attributes**: `dateCreated`, `dateModified` and `dateExpires` are the entity's `createdAt`,
  `modifiedAt` and `expiresAt`, shown (type `DateTime`, three decimals: `2026-12-12T19:33:27.935Z`) when `attrs` names
  them, and usable in `q` and `orderBy`; `servicePath` (type `Text`) is the entity's Scope, `/` with none.
- **`metadata`** chooses the metadata shown: by name, `*` for all; without it, all. The builtin metadata
  `dateCreated` and `dateModified` (the attribute's `createdAt`, `modifiedAt`) are shown when named, and usable in
  `mq`.
- **`orderBy`**: `temperature,!speed` - ascending, `!` descending - on attributes, `id`, `type` and the builtin
  attributes; `geo:distance` orders by the distance from the point of a `georel=near` geo-query, on the
  geo-query's GeoProperty (any, without `geoproperty`: the nearest). An entity without the attribute comes last,
  in either direction. NGSI-LD's `orderBy` (TS 104 175 § 7.6.2), which orders the broker's own entities: a query
  with `orderBy` is not distributed, unless the broker runs with `--orderDistributed`.
- **`options=count`**: the total is in the `Fiware-Total-Count` header.
- **`Fiware-Service`** is the tenant, NGSI-LD's `NGSILD-Tenant`. A service that has no tenant has no
  entities: a query answers an empty array, a retrieve 404. With both headers naming different
  tenants: 400.
- **`Fiware-ServicePath`** is the scope selection, NGSI-LD's `scopeQ`, with its grammar and matching:
  `/a/#` is `/a` and everything below it, `/a/+` one level below, `,` is or, `;` is and - except the
  two paths of NGSIv2's root, which is no NGSI-LD Scope: `/` is the entities with no Scope, `/#` every
  entity. An entity is shown without its Scope, and a retrieve of an entity outside the service path
  is a 404.
- **`scopeQ`** (URL parameter) is NGSI-LD's scope selection, as NGSI-LD has it, beside the strict
  NGSIv2 `Fiware-ServicePath`. One of the two per request.
- **`q`** and **`mq`** are NGSIv2's, as in Orion, translated to NGSI-LD's `q`. With the request header
  **`NGSILD-Features: q`**, `q` is NGSI-LD's instead (OR, grouping, sub-attributes, Relationships), and `mq` is a
  400. `NGSILD-Features` lists the features for which the request takes NGSI-LD's version; `q` is the only one.
  In NGSIv2's `q` and `mq`, a value compared with a time - a builtin attribute or metadata, or `observedAt` - that
  starts with a date (`2026-12-09`, `2026-12-09T10:00:00Z`) is a date, a date alone its first instant (midnight
  UTC). Compared with anything else it is a string, as every NGSIv2 value is.
- **Errors**: NGSIv2's `{ "error", "description" }`, also for errors raised before the operation runs
  (an unknown URL parameter, a non-URI id).
- **Geo-queries**: NGSIv2's (`georel`, `geometry`, `coords` - latitude first) are translated to NGSI-LD's;
  NGSI-LD's (`coordinates` - GeoJSON, longitude first) are taken as they are; one of the two per request.
  `geoproperty` names the GeoProperty the query is on, every one indexed. Without it, NGSIv2's is on any
  GeoProperty of the entity (the broker's `geoproperty=*`), as NGSIv2's one geo attribute, whatever its name;
  NGSI-LD's is on `location`.
- **Distributed operations**: with the broker's `--distributed`, NGSI-LD's. A query and a retrieve also ask the
  Context Sources registered (through NGSI-LD) for them. A query with no selector (`type`, `q`, a geo-query;
  `attrs` only chooses what is shown) is too wide to forward and is answered from the broker's own entities, as is
  a query with `orderBy`.

## Build, install, test

Built against the headers of the broker it is loaded into: the cor libs and coraine's `src/lib`, in
the sibling layout (`COR_LIBS=..`, `CORAINE=$(COR_LIBS)/coraine`). The broker and the plugin must be
built from the same headers, and they check it: the plugin carries coraine's API plugin interface stamp
(coraine's `tools/dbAbiStamp.sh --api`, written into `src/apiAbiStamp.h` on every make), and each side
refuses the other when the stamps differ, exit 1 with a message - coraine's doc/plugin-architecture.md,
"The API plugin interface stamp". A refused plugin is rebuilt against the broker's checkout (`make di`).

    make                 debug build
    make BUILD=release   release build
    make install         into /opt/seamware/plugins/api
    make test            the functional tests (test/funcTests/cases)
    make unit            the unit tests (test/unit)
    make coverage        both, and the share of each source file's lines they run

The functional tests start their own broker on port 19126 (`V2_PORT`), with ramDB as its store, loading this
build of the plugin by path. Entities are created through NGSI-LD and read through NGSIv2.

Needs a broker whose corRest has `problemRender` and `paramHook` (SEAMWARE-cor/corRest#71, #72) and whose corNgsild
has the `mq` parameter (SEAMWARE-cor/corNgsild#145).

### Tests

    make test                      ramDB; V2_DATABASE=corDB or V2_DATABASE=mongoc (V2_MONGO_HOST, V2_MONGO_PORT) for another store
    make unit [T="<text> ..."]     no broker, no database; T: only the tests with the text in <file>.<test>
    make unit-san                  the unit tests under the address and undefined-behaviour sanitizers
    make unit-valgrind             ... and under valgrind
    make coverage                  the unit tests, and the functional tests on a plugin built with gcov's counters

The functional tests send what an NGSIv2 client sends and compare the whole answer. The unit tests (corBase's corUnitTest.h) cover
the pure functions - JEXL, q, geo values, errors - and what no request brings about: a database that fails, a tenant that cannot be
set up. test/unit/broker.c stands in for the broker there. `make coverage` leaves each source with its counts in
obj/coverage/<source>.gcov.

Lines run, 2026-12-29:

| Source | Lines | Run |
|---|---|---|
| v2Builtins.c | 98 | 100.0 % |
| v2Entities.c | 133 | 100.0 % |
| v2EntitiesWrite.c | 901 | 100.0 % |
| v2EntityFromLd.c | 265 | 100.0 % |
| v2EntityToLd.c | 211 | 100.0 % |
| v2EntryPoint.c | 15 | 100.0 % |
| v2Geo.c | 327 | 100.0 % |
| v2Headers.c | 102 | 100.0 % |
| v2Jexl.c | 860 | 99.9 % |
| v2Notify.c | 657 | 100.0 % |
| v2OpQuery.c | 117 | 100.0 % |
| v2Options.c | 33 | 100.0 % |
| v2OrderBy.c | 56 | 100.0 % |
| v2Problem.c | 24 | 100.0 % |
| v2Q.c | 314 | 100.0 % |
| v2Register.c | 11 | 100.0 % |
| v2Subscriptions.c | 951 | 100.0 % |
| v2Types.c | 177 | 100.0 % |
| v2Values.c | 50 | 100.0 % |
| all | 5302 | 99.98 % |

The line left is the `default` of a `switch` in v2Jexl.c over every arithmetic operator there is.

## Licence

Apache-2.0

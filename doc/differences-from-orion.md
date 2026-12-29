# coraine's NGSIv2 compared with Orion's

coraine serves NGSIv2 through this plugin from the same entities it serves through NGSI-LD. Every
difference from Orion follows from that. NGSI-LD's version of a feature is offered on the NGSIv2
routes wherever it does more. A few NGSIv2 freedoms are restricted, so that one entity can be served
correctly through both APIs.

State: this repository's `main`, 2026-12-12. The routes served are in the [README](../README.md#what-it-serves-today).

## What coraine adds

### One set of entities, two APIs

An entity created through NGSI-LD is readable through NGSIv2, and an entity migrated from an NGSIv2
database is readable through NGSI-LD. There is one database and no copy or sync between APIs.
NGSIv2 clients (dashboards, Cygnus-style consumers, existing scripts) keep working while new clients
use NGSI-LD on the same data.

### Two scope selections: strict NGSIv2, and NGSI-LD's

| | `Fiware-ServicePath` header | `scopeQ` URL parameter |
|---|---|---|
| Meaning | strict NGSIv2 | NGSI-LD's scope query language (TS 104 175 § 7.2.5) |
| `/` | the entities on the root path, that is, with no Scope | not a scope query: 400 |
| `/#` | every entity | every entity that has a Scope |
| `/a/#` | `/a` and everything below it | the same |
| `/a/+` | one level below `/a` | the same |
| OR | `,`: `/a,/b` | `,` or `\|` |
| AND | none | `;`: `(/a;/b)` is the entities in both `/a` and `/b` |
| An entity | in one path | in one or more Scopes |

The two are alternatives: one request with both is a 400. `Fiware-ServicePath` gives an NGSIv2 client
exactly what it expects. `scopeQ` adds the single-level wildcard and AND, and selects across the
several Scopes an NGSI-LD entity can be in.

### Two query languages: strict NGSIv2, and NGSI-LD's

`q` is NGSIv2's Simple Query Language, with `mq` for the metadata, exactly as in Orion. A request that sends the
header `NGSILD-Features: q` gets NGSI-LD's `q` (TS 104 175 § 7.2.3) instead:

| | NGSIv2 (no header) | `NGSILD-Features: q` |
|---|---|---|
| AND | `;` | `;` |
| OR | only in a value list: `color==black,red` | also between statements: `temperature>30\|humidity>80` |
| Grouping | none | `(temperature>30\|humidity>80);type=="Room"` |
| Strings | unquoted or single-quoted: `name==R1`, `name=='Room one'` | double-quoted: `name=="Room one"` |
| `:` | the same as `==` | not accepted |
| A dot | a path into the value: `address.zone.name==north` | a sub-attribute: `temperature.accuracy<0.5`; a path into the value is one bracket, the members dotted inside it: `address[zone.name]=="north"` |
| Metadata | `mq=temperature.accuracy<0.5`, AND'ed with `q` | in `q` itself, as sub-attributes; `mq` is a 400 |
| Attribute kinds | Properties | also Relationships (`isIn=="urn:ngsi-ld:Building:B1"`), LanguageProperties, temporal values |

The NGSIv2 form is translated to NGSI-LD's `q`, so both are matched by the same code, and an NGSIv2 client written
for Orion runs unchanged. `NGSILD-Features` is a comma-separated list of the features for which a request takes
NGSI-LD's version. `q` is the only one today, and an unknown name is a 400.

A quoted member name inside the value may hold a dot (`address.'post.code'=='28001'`): it travels `%2E`-encoded,
as NGSI-LD's `q` writes it (`address[post%2Ecode]`).

An NGSIv2 `q` that NGSI-LD's `q` has no way to express is a 400: an attribute or metadata name with a character an
NGSI-LD name cannot hold (`'a.b'==1`; TS 104 175 § 5.2.2.3: letters, digits and `_`), and a value holding a double
quote.

### `type` takes expressions

`type=Room,Building` is a list, as in NGSIv2. `type=(Room;Sensor)` selects the entities that are both:
an NGSI-LD entity can have several types.

### More of the entity is shown

| NGSI-LD | as NGSIv2 |
|---|---|
| a Property's `valueType` | the attribute type (an attribute migrated from NGSIv2 keeps its type this way) |
| a Property without `valueType` | `Number`, `Text`, `Boolean`, `StructuredValue`, `None`, or `DateTime`, `Date`, `Time` (an NGSI-LD typed value) from its value |
| TemporalProperty | `DateTime`, `Date` or `Time`, by its key (`dateTimeValue`, `dateValue`, `timeValue`); `q` and `orderBy` compare it as a time |
| JsonProperty without `valueType` | typed by its `json` as a Property by its value, the `json` as value - how a migrated NGSIv2 value NGSI-LD has no Property for (null, an empty array inside) is kept |
| GeoProperty | `geo:json` |
| Relationship | `Relationship`, the target entity id as value |
| LanguageProperty | `LanguageProperty`, the language map as value |
| sub-attributes | metadata, each with its own type and value |
| `observedAt`, `unitCode` | metadata `observedAt` (`DateTime`) and `unitCode` (`Text`) |
| the sub-attribute `https://uri.fiware.org/ns/v2#unitCode` | metadata `unitCode` - how an NGSIv2 `unitCode` is kept on an attribute NGSI-LD gives no `unitCode` (any but a Property and a ListProperty) |
| an attribute with several instances (`datasetId`) | the default instance, else the first |
| an entity with several types | its first type |

### Every geo attribute can be queried

Orion indexes one geo attribute per entity, the one it keeps as the entity's location; any other geo attribute is
stored but cannot be queried by position. In coraine every GeoProperty is indexed, and the URL parameter
`geoproperty` (NGSI-LD's) names the one a geo-query is on: an entity can have `location`, `deliveryArea` and
`lastSeenAt`, each one queryable. Without `geoproperty`, an NGSIv2 geo-query (`coords`) is on any GeoProperty of
the entity - the broker's `geoproperty=*` ([coraine's geo-queries](https://github.com/SEAMWARE/coraine/blob/main/doc/geo-queries.md)):
it matches when one of them does, as Orion's matches on the entity's one geo attribute, whatever its name. An
NGSI-LD geo-query (`coordinates`) without `geoproperty` is on `location`, as NGSI-LD has it.

`orderBy=geo:distance` orders by the distance to the geo-query's GeoProperty the same way: the one `geoproperty`
names, or, without it, the entity's nearest.

### Geographical queries: NGSIv2's and NGSI-LD's

An NGSIv2 geo-query (`georel`, `geometry`, `coords`) is translated to NGSI-LD's. NGSI-LD's (`georel`,
`geometry`, `coordinates`) is taken as it is, on the same route. One of the two per request.

| | NGSIv2 | NGSI-LD |
|---|---|---|
| Coordinates | `coords=40.4168,-3.7038`: latitude, longitude; pairs separated by `;` | `coordinates=[-3.7038,40.4168]`: GeoJSON, longitude first |
| Geometry | `point`, `line`, `polygon`, `box` (two opposite corners) | `Point`, `LineString`, `Polygon` (a box is a Polygon of its four corners) |
| Inside an area | `coveredBy` | `within` |
| Distance | `near;maxDistance:1000`, `minDistance:` | `near;maxDistance==1000`, `minDistance==` |
| Other relations | `intersects`, `equals`, `disjoint` | the same, and `contains`, `overlaps` |

Entities are stored in NGSI-LD's form, GeoJSON (longitude first), which is what the geo indexes read.

### NGSI-LD's federation

With the broker's `--distributed`, the NGSIv2 routes are distributed as NGSI-LD's are. A query or a retrieve is
also sent to the Context Sources registered for it, and the answer merges their entities. The registrations are
NGSI-LD's (`/ngsi-ld/v1/csourceRegistrations`), made on a tenant to serve that `Fiware-Service`. An NGSIv2 `q` is
forwarded as the NGSI-LD `q` it was translated to. A query with `orderBy` is answered from the broker's own
entities, as NGSI-LD orders only those (TS 104 175 § 10.4.3.4), unless the broker runs with `--orderDistributed`.

Orion's own documentation lists these limits on its NGSIv2 registrations and forwarding, as of 2026-12-08 (Orion's
`doc/manuals/orion-api.md` and `doc/manuals/user/context_providers.md`). None of them applies to coraine's:

| Orion (NGSIv2 registrations) | coraine (NGSI-LD registrations, used by the NGSIv2 routes) |
|---|---|
| a registration cannot be updated (`PATCH /v2/registrations/{id}` is not implemented) | `PATCH /ngsi-ld/v1/csourceRegistrations/{id}` |
| `idPattern` only as `.*`; no `typePattern` | `idPattern` with any regular expression |
| a query's `q` is not applied to the Context Providers' entities | the query's `q` selects among the Context Sources' entities too |
| several Context Providers are asked one after the other | asked in parallel |

### Deletions in notifications: `*` in attrs, `dateDeleted`, a deleted value `null`

A subscription's `notification.attrs` takes `*` - every attribute - beside the builtin attributes it names; Orion
takes `attrs=*,dateModified` in a query, not in a subscription, where `*` gives no attribute at all. A builtin
`dateDeleted` (attribute: an entity deleted; metadata: an attribute deleted) carries the deletion's time, which Orion
does not notify. A deleted attribute's value is `null`. README, [Deletions](../README.md#deletions).

### `POST /v2/op/notify` deletes, and leaves the builtins out

As in Orion, each entity of the notification is upserted as `POST /v2/op/update`'s `append` does it. Additions, for
a broker keeping a copy of another's entities: an entity whose builtin attribute `alterationType` is `entityDelete`
is deleted (Orion re-creates it on the copy), and one already gone is no failure; an attribute whose metadata
`actionType` is `delete` (normalized) is deleted after the upserts, as `POST /v2/op/update`'s `delete` deletes it,
and one already gone is no failure; the builtin attributes and metadata the notification carries (`dateCreated`,
`dateModified`, `dateDeleted`, `alterationType`, `previousValue`, `actionType`) are not written - a write that names
them is a 400 here, so the copy would otherwise refuse the notification.

### JEXL: `!`, unary minus, attribute names with operators

The macros' JEXL (src/v2Jexl.c) has `!` and the unary minus (`A||-1`), which Orion's lists as known limitations
(the first not supported, the second failing to `null`). A macro that is exactly the name of an attribute is that
attribute's value even when the name has an operator in it (`${temperature-basic}`); Orion's subtracts. JEXL's
relative filters (`a[.x == 1]`) are not taken (a failure: `null`). A float result is rendered as any
float of the broker, 9 decimals at most (`1.1442228` where Orion has `1.144222799920162`).

A subscription's `condition.jexlExpression` has the same JEXL and context, but for `metadata.<attr>.previousValue`
and `actionType`: it is evaluated where the subscription is matched, on the entity as stored, before the change's
previous values are added for the notification - they are undefined there (`null`).

### Multi-tenancy is always on

`Fiware-Service` is the tenant (NGSI-LD's `NGSILD-Tenant`). No start-up flag is needed. A service that
has no entities answers as in Orion: an empty array for a query, 404 for a retrieve.

## What coraine restricts, and why

Each restriction is what lets one entity be the same entity through both APIs.

| | Orion | coraine | Why |
|---|---|---|---|
| Entity id | any string, up to 256 characters, a few characters forbidden | a URI; a non-URI id is a 400 | an NGSI-LD entity id is a URI |
| Entity key | id + type + service path: one id can be several entities | the id: one id is one entity | NGSI-LD's key is the id. The migration builds a unique id from the three, e.g. the type in a URN |
| Names (types, attributes, metadata) | plain strings | expanded and compacted: see [Names](#names) | NGSI-LD names are IRIs |
| Characters in a name a write gives | most characters | a letter, then letters, digits or `_` (`prefix:name`), or an IRI: a `.`, a `-` or a leading digit is a 400 | TS 104 175 § 5.2.2.3; in NGSIv2's q a `.` is a path. The migration renames such names (`--rename`) |
| Attributes named `scope`, `createdAt`, `modifiedAt`, `deletedAt` or `expiresAt`, metadata named `createdAt`, `modifiedAt` or `deletedAt` | attributes and metadata as any | a 400: the name is reserved | NGSI-LD's own members of an entity and of an attribute: one of a user cannot be told from them |
| A query with no selector | forwarded to the Context Providers | answered from the broker's own entities | NGSI-LD does not forward a query that selects nothing (too wide, TS 104 175 § 10.4.3.4) |
| `typePattern` in `POST /v2/op/query` | a regular expression on the type | a 400 | an entity type is an NGSI-LD type (an IRI): NGSI-LD queries select types by name, no store takes a pattern. A subscription has one: `x-ngsiv2-typePattern` ([type patterns](../README.md#type-patterns)) |
| An item of `entities` with no `type` in `POST /v2/op/query` | any type, forwarded | any type, answered from the broker's own entities | an NGSI-LD EntitySelector of any type (`"*"`) implies local scope (TS 104 175 § 5.2.6.6.3) |
| A `geo:point`, `geo:line`, `geo:polygon`, `geo:box` value read back | the strings as written | the points as the broker writes numbers (`40.4168000` reads `40.4168`); a box its south-west and north-east corners; a polygon closed | stored as GeoJSON, a GeoProperty, so NGSI-LD geo-queries and clients see a geometry |
| `Fiware-ServicePath` of a creation | one path | one path; the root `/` is no Scope | the service path is the entity's NGSI-LD Scope |
| A subscription id | 24 hex digits | `<8 hex>:<4 digits>`, given by the broker; a migrated subscription keeps its own | the NGSI-LD Subscription's id is `urn:ngsi-ld:Subscription:<it>` |
| A subscription in `GET /v2/subscriptions` | every subscription | every subscription that notifies in an NGSIv2 format; one in an NGSI-LD format is a 404 on `/v2/subscriptions/{id}` | the format decides what a subscription's notifications are; an NGSI-LD one has no NGSIv2 form |
| A subscription's `geo:box` read back | the box | its polygon | stored as NGSI-LD's geoQ, a GeoJSON geometry |
| `notification.attrsFormat` `legacy` | NGSIv1's notification | a 400 | NGSIv1 is not served |
| A body whose `Content-Type` the route does not take (`text/plain` anywhere but `/attrs/{attrName}/value`) | 415 with an error body | 415, no body | the broker answers it before the route, as NGSI-LD has it (TS 104 176: just a 415 HTTP status code) |

## Names

An NGSIv2 request carries no `@context`, yet NGSI-LD names are IRIs. An NGSIv2 name is expanded, and
the answer's names compacted, in this order:

1. **The broker's default user `@context`** (`--defaultUserContext`). For a database migrated from
   NGSIv2, this is the `@context` the migration writes, with the long name the data owner gave each
   type, attribute and metadata.
2. **The core `@context`'s `@vocab`**: any other name `X` is
   `https://uri.etsi.org/ngsi-ld/default-context/X`.

Either way the client sees the name it sent, and an NGSI-LD client sees the same entity: with the same
`@context`, under the same names. Short names are never refused, since every NGSIv2 name is one.

The default user `@context` is the broker's, so it also applies to an NGSI-LD request that sends none.

## Same as Orion

- Errors are `{ "error", "description" }`, with Orion's error names (`BadRequest`, `NotFound`, ...).
  This includes errors raised before the operation runs: an unknown URL parameter, a non-URI id.
- `options=keyValues`, `options=values` and `options=unique`, and `options=count` with the total in
  `Fiware-Total-Count`. `values` gives the attributes in the order of `attrs`; one the entity has not is
  `null` in its place, so each position is always the same attribute. `unique` leaves out, in a list, an
  entity whose values array was already given, and in one entity a value already given.
- `GET /v2/entities/{entityId}/attrs`, `/attrs/{attrName}` (404 `The entity does not have such an attribute`)
  and `/attrs/{attrName}/value`, with its `text/plain`.
- `id`, `idPattern` (a regular expression), `limit`, `offset`.
- `options=skipForwarding`: answered from the broker's own entities, no Context Source asked (NGSI-LD's `local=true`),
  on every route, writes included.
- `attrs` chooses the attributes shown, and only that: an entity with none of them is shown with its id and type.
  `*` is every attribute.
- `metadata` chooses the metadata shown, by name, `*` for all.
- The builtin attributes `dateCreated`, `dateModified`, `dateExpires` (the entity's `createdAt`, `modifiedAt`,
  `expiresAt`) and builtin metadata `dateCreated`, `dateModified` (the attribute's): shown only when `attrs` or
  `metadata` names them, usable in `q`, `mq` and `orderBy`.
- `orderBy`: `temperature,!speed`, with `id`, `type`, the builtin attributes, and `geo:distance` after a
  `georel=near` geo-query.
- `q` and `mq`, with no `NGSILD-Features` header. `~=` is a regular expression match. A builtin attribute or
  metadata compares with a date (`dateModified>2026-12-09T10:00:00Z`).
- A query with no filter returns every entity (with `limit`).
- `POST /v2/op/query`: the query of `GET /v2/entities` with `entities`, `attrs`, `metadata` and `expression` (`q`,
  `mq`, `georel`, `geometry`, `coords`) in the payload, and `limit`, `offset`, `orderBy` and `options` in the URL.
  An entity is returned when one item of `entities` matches it: its `id` (or `idPattern`) and its `type`; an item
  with no `type` is any type. An item has `id` or `idPattern`, one of them.
- `POST /v2/entities`, with `options=keyValues` and `options=upsert`: 201 and `Location`, 422 `Already Exists`,
  upsert 204; an attribute or metadata with no type typed by its value, no entity type `Thing`; the builtin names
  refused as attribute and metadata names (README, "NGSIv2 attributes as NGSI-LD's").
- `DELETE /v2/entities/{entityId}`, with `type`, in the service path given.
- The attribute routes - `POST`, `PATCH`, `PUT /v2/entities/{entityId}/attrs`, `PUT` and `DELETE
  /attrs/{attrName}`, `PUT /attrs/{attrName}/value` (JSON or `text/plain`) - with `type` and the options `keyValues`,
  `append` (strict append), `overrideMetadata` and `flowControl`: 204; 422 `PartialUpdate` or `Unprocessable` naming
  the attributes that exist (`append`) or do not (`PATCH`); 404 `The entity does not have such an attribute`;
  metadata not named in an update kept.
- `POST /v2/op/update` with `actionType` `append`, `appendStrict`, `update`, `delete`, `replace` and the options
  `keyValues`, `overrideMetadata`, `flowControl`: each entity in order as its single-entity request, no rollback;
  204; the failures named together (`do not exist: E1/T - [ A ], E2/T [entity itself]`) with 422 `PartialUpdate`,
  404 `NotFound` or 422 `Unprocessable`; the body errors (`empty entities vector`, `Unrecognized field in JSON
  payload: /x/`, the missing `/entities/` or `/actionType/`). The unknown-`actionType` text lists `appendStrict`
  spelled right (Orion's says `appendStric`). An error that is no missing entity or attribute (a 500, say) is
  answered as it is, and the entities after it are not run.
- `GET /v2/types` and `GET /v2/types/{entityType}`: each type's attributes with their NGSIv2 types, its entity
  count, `options` `values`, `noAttrDetail`, `count`, `limit` (default 20) and `offset`, a `Fiware-ServicePath`;
  types, attributes and attribute types sorted by name. A type no entity has is 404 `Entity type not found`.

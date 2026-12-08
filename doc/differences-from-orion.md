# coraine's NGSIv2 compared with Orion's

coraine serves NGSIv2 through this plugin from the same entities it serves through NGSI-LD. Every
difference from Orion follows from that. NGSI-LD's version of a feature is offered on the NGSIv2
routes wherever it does more. A few NGSIv2 freedoms are restricted, so that one entity can be served
correctly through both APIs.

State: this repository's `main`, 2026-12-08. Two routes are served: `GET /v2/entities` and
`GET /v2/entities/{entityId}`. The [last section](#not-served-yet) lists what is not served yet.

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

### `q` is NGSI-LD's query language

NGSIv2's Simple Query Language is an AND of statements (`;`), with OR only inside a value list
(`color==black,red`). NGSI-LD's `q` (TS 104 175 § 7.2.3) adds:

- **OR between statements**: `temperature>30|humidity>80`.
- **Grouping**: `(temperature>30|humidity>80);type=="Room"`.
- **Sub-attributes** (NGSIv2's metadata) in the same expression as attribute values:
  `temperature.accuracy<0.5`. In NGSIv2 that needs a separate `mq` parameter.
- **Paths into a structured value**: `address[city]=="Madrid"`.
- **Every attribute kind**: Relationships (`isIn=="urn:ngsi-ld:Building:B1"`), LanguageProperties,
  and the temporal values (`observedAt`, DateTimes).

### `type` takes expressions

`type=Room,Building` is a list, as in NGSIv2. `type=(Room;Sensor)` selects the entities that are both:
an NGSI-LD entity can have several types.

### More of the entity is shown

| NGSI-LD | as NGSIv2 |
|---|---|
| a Property's `valueType` | the attribute type (an attribute migrated from NGSIv2 keeps its type this way) |
| a Property without `valueType` | `Number`, `Text`, `Boolean`, `StructuredValue`, `None`, or `DateTime` from its value |
| GeoProperty | `geo:json` |
| Relationship | `Relationship`, the target entity id as value |
| LanguageProperty | `LanguageProperty`, the language map as value |
| sub-attributes | metadata, each with its own type and value |
| `observedAt`, `unitCode` | metadata `observedAt` (`DateTime`) and `unitCode` (`Text`) |
| an attribute with several instances (`datasetId`) | the default instance, else the first |
| an entity with several types | its first type |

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
| Strings in `q` | unquoted or single-quoted | double-quoted: `name=="Room one"` | NGSI-LD's grammar |
| A dot in a `q` path | a path into the value (`address.city`) | a sub-attribute (`temperature.accuracy`); a path into the value is `address[city]` | NGSI-LD's grammar |
| `:` for `==` in `q` | accepted | not accepted | NGSI-LD's grammar |
| Context providers | a query is forwarded to the Context Providers registered for it | the NGSIv2 routes answer from the broker's own entities only | NGSI-LD's distributed operations are served on the NGSI-LD routes |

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
- `options=keyValues`, and `options=count` with the total in `Fiware-Total-Count`.
- `id`, `idPattern` (a regular expression), `attrs`, `limit`, `offset`.
- `~=` in `q` is a regular expression match, in both.
- A query with no filter returns every entity (with `limit`).

## Not served yet

Write operations (create, update, delete, batch); subscriptions and notifications (including custom
notifications); registrations; `GET /v2/types`; `options=values` and `options=unique`; `orderBy`;
geographical queries (`georel`, `geometry`, `coords`); `mq` and the `metadata` URL parameter.

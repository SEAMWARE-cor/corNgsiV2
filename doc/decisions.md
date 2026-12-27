# NGSIv2 on coraine: design decisions

The decisions behind this plugin and the NGSIv2 database migration (coraine's `tools/migrate/orionExport.py`), with
the date each was taken and why. What the plugin does today is in the [README](../README.md); how it differs from
Orion in [differences-from-orion.md](differences-from-orion.md). A decision marked *planned* is not built yet.

## Principles

| Date | Decision | Why |
|---|---|---|
| 2026-12-06 | NGSIv2 and NGSI-LD serve the same entities: one database, never two datasets. Every short name (entity type, attribute, metadata, and an attribute type kept as `valueType`) is expanded with one user @context - the broker's default user context, the same file the migration expands with. | Both APIs must see one dataset; NGSI-LD names are IRIs. |
| 2026-12-07 | NGSIv2 is restricted where sharing the database needs it: an entity id is a URI (a non-URI id is a 400), and the key is the id alone. How an Orion entity's key (id, type and service path) becomes that id is the data owner's choice in the migration, made in c3 (see The migration). | An NGSI-LD entity id is a URI and is the entity's key. |
| 2026-12-07 | Where NGSI-LD does more (q, geo-queries, scopes, federation), the NGSIv2 routes offer the NGSI-LD version too. | Enhancements to NGSIv2 are welcome; a client opts in. |
| 2026-12-11 | The plugin is a wrapper over the broker's NGSI-LD operations (Query Entities, Create Entity, Append Entity Attributes, ...); it never reads or writes the store itself. | Registrations, distributed operations and authorization then apply to NGSIv2 requests as to NGSI-LD ones. |
| 2026-12-11 | NGSIv1 is never implemented. | |
| 2026-12-13 | Orion's administration routes (`/version`'s Orion body, `/statistics`, `/admin/...`) are not served: coraine's own administration routes are the broker's, for now. | KZ: what coraine has. |

## Entities and attributes

| Date | Decision | Why |
|---|---|---|
| 2026-12-06 | `Fiware-ServicePath` is the entity's NGSI-LD Scope; `Fiware-Service` its tenant. | The nearest NGSI-LD concepts. |
| 2026-12-22 | History: an NGSIv2 write is recorded by the broker's temporal store (`--troe`) as the NGSI-LD write is, and read with NGSI-LD's temporal API; no NGSIv2 history route (QuantumLeap's or STH-Comet's API). The time axis is the metadata `observedAt` (NGSI-LD's), else `modifiedAt`; `TimeInstant` and `dateObserved` are not time axes. | The broker already records every change; one history API. |
| 2026-12-08 | The path `/` is no Scope (it selects the entities without one); `/#` selects every entity. `scopeQ` stands beside the header with its NGSI-LD meaning; both in one request is a 400. A `Fiware-Service` that does not exist has no entities: `[]` for a query, 404 for a retrieve. | NGSI-LD gives a Scope at least one level, so `/` cannot be one. The header keeps NGSIv2's meaning, `scopeQ` offers NGSI-LD's. |
| 2026-12-10 | A tenant name is `[A-Za-z0-9_]`, lowercased, with a length limit; the migration renames the others. Tenants are kept one to one. | Every store must hold the name, history stores included. |
| 2026-12-06, confirmed 2026-12-10 | An attribute's NGSIv2 type is kept as the NGSI-LD `valueType`, and only where the NGSIv2 API could not derive it back from the NGSI-LD form (`Float`, a `Text` that is null, `geo:point`, ...). | Reads give the type back as written, with as few long names as possible. |
| 2026-12-10 | A value NGSI-LD has no Property for - null, an empty array anywhere inside - is a JsonProperty. An array of one is one too: NGSI-LD reads a Property's array of one as its element. | Nothing is lost, and it reads back as written. |
| 2026-12-12 | An attribute of NGSIv2 type `Relationship` is an NGSI-LD Relationship when its value is a URI, a ListRelationship when an array of URIs; otherwise a Property with `valueType` `Relationship`. No guessing from names (`refXxx`). In the migration an attribute named in `--relationships` is a Relationship too. | A Relationship wherever NGSI-LD can hold one; the type reads back the same either way. |
| 2026-12-08 | A geo value is stored as GeoJSON (longitude first). `geo:point`, `geo:line`, `geo:polygon`, `geo:box` keep their type in `valueType` and read back as NGSIv2's `"lat, lon"` points. The migration keeps Orion's geo attribute name. | NGSI-LD geo-queries and clients see a geometry; NGSIv2 clients see what they wrote. |
| 2026-12-08 | With no `geoproperty`, a geo-query looks at any GeoProperty of the entity (`geoproperty=*`). | NGSIv2's geo-query uses the entity's geo attribute, whatever its name. |
| 2026-12-09 | `DateTime` is a TemporalProperty (`dateTimeValue`). | `q` and `orderBy` compare it as a time. |
| 2026-12-07 | The metadata `TimeInstant` stays a Sub-Attribute of that name (not `observedAt`). | It is the user's metadata, not the broker's observation time. |
| 2026-12-12 | The metadata `unitCode` is NGSI-LD's `unitCode` when it is a string on an attribute stored as a Property or a ListProperty; on any other attribute, or with a value that is not a string, it is the Sub-Attribute `https://uri.fiware.org/ns/v2#unitCode`. Both read back as the metadata `unitCode`, an update moves it between the two forms, and `mq=attr.unitCode` selects on either. | NGSI-LD gives only a Property and a ListProperty a `unitCode`, a string; NGSIv2 has one on every attribute. |
| 2026-12-11 | NGSIv2 shows an attribute's default instance only (no `datasetId`); an attribute with none is not shown. | NGSIv2 has no `datasetId`. |
| 2026-12-10, 2026-12-12 | A name is checked in this order: a URI is a long name, accepted whatever its characters (`urn:ex:temp.in`); else a short name must be a letter, then letters, digits or `_`; else 400 - on NGSIv2 and NGSI-LD writes alike. A short name NGSI-LD cannot hold (a `.`, a `-`, a leading digit) is renamed in the migration (`--rename`, the scan proposes; c3 asks the user). | TS 104 175 § 5.2.2.3 restricts short names to letters, digits and `_`; in q a `.` is a path. |

## Writes

| Date | Decision | Why |
|---|---|---|
| 2026-12-12 | An NGSIv2 write is converted to the NGSI-LD body it is stored as (the exact inverse of the read side and of the migration) and run by the NGSI-LD operation. | One conversion rule set for the plugin and the migration. |
| 2026-12-12 | An attribute update keeps the metadata it does not name (`options=overrideMetadata` replaces them); errors carry Orion's texts (`PartialUpdate`, `Unprocessable`, `The entity does not have such an attribute`). | Existing NGSIv2 clients see Orion's behaviour. |
| 2026-12-12 | `POST /v2/op/notify` is an upsert that keeps the attributes the notification has not (Orion's `append`; NGSI-LD's Batch Upsert with `options=update`), 200. An entity with the builtin `alterationType` `entityDelete` is deleted, idempotently; the notification's builtin attributes and metadata are not written. | The route exists for a broker to keep a copy of another's entities through subscriptions: a partial notification (`attrs`, `onlyChangedAttrs`) must not drop the rest, and a delete must not re-create the entity. |
| 2026-12-13 | An update looks at the entity through the read Append Entity Attributes - or Batch Entity Update / Upsert - does anyway: the routine calls the plugin's hook (`corNgsild.attrsAppendHook`) with the entity it read, before writing. PATCH and POST `/attrs`, PUT `/attrs/{attrName}` and `.../value` are one read and one write; `/v2/op/update` of updates only, or of appends only (`append`, `appendStrict`), each entity once, is one Batch Entity Update - or Upsert, `?options=update` - one bulk read and one bulk write. With a registration in the broker, and for an op/update naming an entity twice, the item-by-item path (a Retrieve Entity first, then the write) stays. | A read of its own before the routine's doubled the reads of every update; ten writes of an op/update were ten journal waits on MongoDB. Retrieve Entity asks the registrations too: with one in the broker the plugin's view of the entity has to include them. |

## Queries

| Date | Decision | Why |
|---|---|---|
| 2026-12-08 | `q` and `mq` are NGSIv2's by default, translated to one NGSI-LD q; the header `NGSILD-Features: q` (a comma list, for later features too) makes `q` NGSI-LD's, and `mq` is then a 400. NGSIv2's `~=` is a regular expression, as NGSI-LD's. | Strict NGSIv2 for existing clients; NGSI-LD's richer q for those that ask. |
| 2026-12-09 | In an entity selector, an `id` makes `idPattern` ignored; the selectors are OR'ed in the store. | TS 104 175 § 5.2.6.6.3. |
| 2026-12-09 | `/v2/types` serves what the store's type list gives cheaply (`values`, `noAttrDetail`, counts); the attribute types are a 501 until the stores aggregate them. | NGSIv2 attribute types are per value; the stores aggregate NGSI-LD types only. |
| 2026-12-12 | `GET /v2/types` aggregates the entities through NGSI-LD's Query Entities (`getEntities`, local, pages of 1000, the `Fiware-ServicePath` as scope selection), each made NGSIv2 by the code `GET /v2/entities` uses; `options=values` with no service path uses the LD type routine (`getTypes`). No store change. KZ chose this over aggregating NGSIv2 types in each store. | The attribute types are always the ones `GET /v2/entities` shows; `/v2/types` is a discovery call, not a hot path. |

## Registrations and federation

| Date | Decision | Why |
|---|---|---|
| 2026-12-09 | No NGSIv2 registrations: NGSI-LD registrations serve the NGSIv2 routes, and the NGSIv2 queries are distributed. | NGSI-LD registrations do more (any `idPattern`, updatable, parallel sources). |
| 2026-12-12 | `GET /v2` gives Orion's four members, `registrations_url` too (Orion's API has it mandatory); `/v2/registrations` answers 501 `NotImplemented`, naming NGSI-LD's registrations. | Full NGSIv2 compliance of the entry point; a client following the link learns where registrations are. |
| 2026-12-13 | `/v2/registrations` stays a 501: NGSI-LD's registrations serve the NGSIv2 routes (confirming 2026-12-09). | KZ: we use NGSI-LD registrations. |
| 2026-12-13 | `options=skipForwarding` is NGSI-LD's `local=true` (TS 104 176 § 6.4.11), on the NGSIv2 routes only: no registration is considered, for a query, a retrieve or a write. NGSI-LD's routes keep `local` and refuse the option. | Orion's option is NGSI-LD's concept; one mechanism in the broker. |

## Subscriptions

| Date | Decision | Why |
|---|---|---|
| 2026-12-09 | An NGSIv2 subscription is an NGSI-LD Subscription whose `notification.format` is `x-ngsiv2-normalized`, `-simplifiedNormalized`, `-keyValues`, `-simplifiedKeyValues` or `-values`; notifications carry `Ngsiv2-AttrsFormat`. No origin member: `GET /v2/subscriptions` lists every subscription that notifies in an NGSIv2 format, whichever API created it. Names are rendered as `GET /v2` renders them. | One subscription model; NGSIv2 receivers (Cygnus, QuantumLeap, ...) keep working. |
| 2026-12-07 | Custom notifications are an extension member, `x-ngsiv2-httpCustom` (method, headers, qs, payload templates), designed from the NGSI-LD side; it is to be proposed to ETSI. | NGSI-LD has nothing like it. |
| 2026-12-10 | A subscription's `q` and `mq` are translated to one NGSI-LD q (in the migration and on `POST /v2/subscriptions`); no NGSIv2-q marker on the subscription. `GET /v2/subscriptions` gives that q back. | One q language in the broker. |
| 2026-12-10 | `alterationTypes` map onto NGSI-LD triggers plus `x-ngsiv2-notifyOn` (`change`: the value or a sub-attribute changed; `valueChange`: the value). | NGSI-LD notifies every update; NGSIv2's `entityChange` only a real change. |
| 2026-12-10 | `onlyChangedAttrs` is `x-ngsiv2-onlyChangedAttrs`, honoured by every format; `covered` is `x-ngsiv2-covered`, NGSIv2 formats only; `maxFailsLimit` is `x-ngsiv2-maxFailsLimit`, reaching it a state of its own (`stopped`) that only re-activating clears. | Each NGSIv2 item kept, none changing NGSI-LD's own behaviour. |
| 2026-12-11 | A subscription notifying in an NGSIv2 format has a bare id (no `urn:ngsi-ld:Subscription:`); MQTT publishes the bare NGSIv2 body. | NGSIv2 receivers expect Orion's form; the format decides. |
| 2026-12-11 | `exceptAttrs` is NGSI-LD's `omit`; `oneshot` an NGSI-LD member (inactive after one notification, re-armed by an update); the notification metadata list is `x-ngsiv2-metadata` (`dateCreated`, `dateModified`, `previousValue`, `actionType` from what the broker knows). | Reuse NGSI-LD where it has the concept. |
| 2026-12-12 | `/v2/subscriptions` converts with the migration's rules (`orionExport.py`): `typePattern` `.*` and no type are `type` `"*"`; the service path `/` is `!scope` in `q`, a deeper path `scopeQ`; a `httpCustom` url with macros goes in the template; MQTT credentials go in the endpoint URI. `throttling` 0 is none (NGSI-LD's must be over 0). | The migrated subscription and the one created on `/v2/subscriptions` are the same. |
| 2026-12-12 | A subscription in an NGSI-LD format is not shown on `/v2/subscriptions` (404, left out of the list). `PATCH` replaces the members it gives, a removed one by `urn:ngsi-ld:null`. A GET shows an MQTT password as `*****`. | An NGSI-LD format has no NGSIv2 rendering; Orion's PATCH semantics; Orion shows the password so too. |
| 2026-12-12 | The builtin attributes of a notification come from `notification.attributes` (as Orion's `attrs`): the broker marks the entity with `x-ngsiv2-alterationType` (an update is `entityChange` when a change reached a type or a sub-attribute, else `entityUpdate`) and gives the times; an NGSIv2-format subscription is notified a deleted entity as it was (NGSI-LD's deletion body is for NGSI-LD formats). The builtin DateTimes have three decimals, as Orion's. | Full NGSIv2 compliance: Orion's notification receivers read these. |
| 2026-12-12 | JEXL in custom notification macros is the plugin's own evaluator in C (src/v2Jexl.c, in ngsiv2.so; no library): JEXL's grammar and Orion's transformations, evaluated as parsed over the notification's entity (a lookup, nothing copied). Orion's failsafe (a failure is `null`) and `evalPriority`. | Orion's JEXL library (cjexl) is not public; KZ: a dependency only inside the plugin .so, never in the broker. |
| 2026-12-13 | `subject.condition.jexlExpression` is the NGSI-LD Subscription member `x-ngsiv2-jexlExpression` (corNgsild), evaluated by the plugin where the broker matches the subscription, after `q` (`ldSubV2JexlMatch`): the macros' JEXL (src/v2Jexl.c) over their context, the entity as stored made NGSIv2. Notified only if `true`. Any non-empty string is taken, as Orion takes it: a JEXL that fails is `null` (Orion's failsafe), never a 400. Without the plugin a subscription with it is refused, and one stored notifies nothing. | Orion's semantics ("triggered only when the expression evaluates to `true`", both with `expression`); a check at creation would refuse subscriptions Orion keeps, and the migration carries them over. Evaluated with `q`, not when rendering: an entity filtered out is no notification (no failure counted, no throttling slot). |
| 2026-12-12 | `mqttCustom` is the extension member `x-ngsiv2-mqttCustom` of an `mqtt[s]://` endpoint (`topic`, `payload` / `json` / `ngsi`), as `x-ngsiv2-httpCustom` is of an HTTP one; the topic is rendered per notification into the endpoint's uri. MQTT's retain flag is the notifierInfo key `MQTT-Retain` (`true` / `false`), an extension beside TS 104 243's `MQTT-QoS` and `MQTT-Version`, read by the MQTT bridge - so an NGSI-LD subscription can retain too. A custom `payload` of `""` is the default payload, as in Orion. | Orion's `mqttCustom` and `retain`; a transport parameter belongs in notifierInfo. |
| 2026-12-12 | `contextReferences` reads each entity through `ldNotifyEntityRead` (corNgsild): the broker registers its local read at startup, and the library gives the entity in a notification's shape, in the notification's tenant. The plugin never calls the store. | The plugin is a wrapper over the NGSI-LD service layer; an LD GET routine would overwrite the response of the request being served. |
| 2026-12-11 | Splitting a notification's entities by source has its own command-line option for subscriptions (default: not split); queries keep theirs. | A query's split and a subscription's are different choices. |
| 2026-12-27 | Kafka notifications, `kafka` and `kafkaCustom`, as Orion has them: the message is the notification alone; `Fiware-Service`, `Fiware-ServicePath` and `Ngsiv2-AttrsFormat` are Kafka headers; no key unless the subscription gives one; a custom header's name in lowercase. The NGSI-LD endpoint is `kafka://host:port/<topic>`, everything else in `notifierInfo` - user and password too, not in the uri as MQTT's - and `x-ngsiv2-kafkaCustom` the template. Replaces 2026-12-13 (built once accepted in ETSI). | KZ: for NGSIv2 what Orion does, for NGSI-LD the form of the MQTT endpoint; built now, ETSI will take a long time. A password in a uri needs escaping, and ends up in logs. |

## The migration

| Date | Decision | Why |
|---|---|---|
| 2026-12-06 | The readers are coraine programs (`tools/migrate`); c3 runs them. The reader came first, then this plugin. | The broker owns the format; c3 owns the dialog. |
| 2026-12-07 | How an id is built from Orion's id, type and service path is the data owner's choice (an id template with presets; the scan reports collisions, the export refuses a rule that merges entities). | NGSIv2's key is id + type + service path; NGSI-LD's the id. |
| 2026-12-07 | Expanding undefined names with the core context's `@vocab` is not recommended, and the user's choice: offered, never the default. | Names should be the user's IRIs. |
| 2026-12-10 | The readers only read Orion's database, and the migration builds a new one: no backup step. A coraine export (store to stream) is parked. | The user's data is never at risk. |
| 2026-12-21 | Deletions in notifications, for a history keeper (KZ's go, 12-21): `*` in `notification.attrs` is every attribute beside the builtins named; a builtin `dateDeleted` - attribute (entity deleted) and metadata (attribute deleted) - is the deletion's time; a deleted attribute's value is `null`, not `urn:ngsi-ld:null`; `POST /v2/op/notify` deletes an attribute notified with `actionType` `delete`. Extensions of this plugin's. | One subscription carries the changes, the deletions and their times; NGSI-LD's notation stays out of NGSIv2. |
| 2026-12-21 | A subscription's attribute names (`attrs`, `exceptAttrs`, `condition.attrs`) are checked as NGSI-LD checks a name before the subscription is made: 400, nothing stored. | The broker checked them only once the subscription was stored: 201 with the error as body. |

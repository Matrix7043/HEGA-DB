# Catalog service

```
catalog_microservice [--sample-tables] [--manifests <directory>]
```

- A new catalog (`data/catalog.db`) has no tables.
- `--sample-tables` seeds a new catalog with `users` and `orders`. For development only: they have no storage, so queries on them fail on the server.
- `--manifests` is the storage manifest directory (default `~/.hegadb/catalog`).

## Storage check

At startup the service compares the catalog with the manifests and prints one `WARNING` per difference. It never changes either side. Column names, types and positions are compared. Nullability is not, because manifests do not record it.

## Repairing a mismatch

Nothing is deleted automatically. Back up `data/catalog.db`, then, with the service running, use [grpcurl](https://github.com/fullstorydev/grpcurl) from the repository root:

```bash
call() {
  grpcurl -plaintext -import-path protocol/proto -import-path transport/src/grpc/proto \
    -proto catalog_service.proto -d "$2" localhost:50052 hegadb.transport.grpc.CatalogService/"$1"
}
```

| Warning | Repair |
|---|---|
| table in the catalog but not in storage | Load its data into storage, or drop it from the catalog. |
| table in storage but not in the catalog | Create it in the catalog with the columns in its manifest. |
| column differs | Drop the table from the catalog, then create it to match the manifest. |
| unreadable manifest | Restore the file or regenerate it with `hegadb_setup`. |

Drop a table:

```bash
call DropTable '{"name": "users"}'
```

Create a table. `data_type` is `INTEGER`, `FLOAT`, `STRING` or `BOOLEAN`, and `ordinal` is the manifest's `slot_index`:

```bash
call CreateTable '{"table": {"name": "EXAMPLE", "columns": [
  {"name": "id", "data_type": "INTEGER", "nullable": false, "ordinal": 0},
  {"name": "name", "data_type": "STRING", "nullable": false, "ordinal": 1}]}}'
```

Restart the service to run the check again.

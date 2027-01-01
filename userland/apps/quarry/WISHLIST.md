# Quarry wishlist

These ideas are unscheduled. The [user manual](../../../docs/manuals/Quarry.md) covers the
features you can use today.

## Open Snapshot

Open an existing database as an editable copy in memory. Release the source
file once the copy is complete. Try schema changes, run a migration or
commit a transaction without changing the original. Offer **Save As** to
keep the result in a new database. The source may have changed while the
copy was open, so avoid writing the snapshot back over it.

## New In-Memory DB

Start with an empty SQLite database in RAM for experiments. Let the user
create tables and run queries without first choosing a filename. Offer
**Save As** to keep the database or discard it on close.

# Versioning

- The project follows semantic versioning (`VERSION`, tags `vX.Y.Z`).
- The API level is an integer in the manifest (`api`). A new level comes only with a change that breaks addons, and then
  with a major version of the project. New rights or events raise the minor version; addons declare what they need.
- Lua function names belong to the API level: renaming or removing one is a new level, adding one is not.
- The package format (M2PK), the channel format and the index format have their own format numbers.

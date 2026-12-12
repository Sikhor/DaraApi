# DaraApi agent instructions

- DaraApi provides HTTP APIs for the Dara Empire Unreal multiplayer game.
- Keep existing endpoint contracts compatible with released Unreal clients.
- Document endpoint paths, methods, status codes, and JSON response fields when changing the API.
- Keep credentials, signing keys, and local configuration out of Git and logs.
- Keep DaraApi and uDaraChat changes in their respective repositories.
- Run `make test` before committing API changes.
- Leave commands that prompt for GitHub or SSH credentials to the repository owner.

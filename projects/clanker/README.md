# Clanker

The clanker GUI app.

It's a GUI Chat application that is used to manage agents in projects. Just use
claude/codex/gemini/local from a single place.

## Quickstart

```bash
nix run .#clanker
```

## Features

- multiple model providers (each uses it's own harness): claude, codex, gemini
- multiple open projects in the same GUI
- each project can have todo trees
- each agent can run background tasks
- agents can use subagents
- agents can ask questions

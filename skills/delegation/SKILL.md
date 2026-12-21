---
name: delegation
description: Delegate independent Clanker work and verify the handoff.
---

# Delegation

Delegate only when authorized and when the work splits into independent
parts. Use `list_agents` to find an available worker and `create_agent`
when needed. For bounded research or implementation, prefer an available
model with low or medium thinking. Handle higher-reasoning work yourself
when delegation would add overhead or context loss.

Give a research worker a specific question. Ask for evidence, file
paths, and any uncertainty that affects the answer. Give an
implementation worker a distinct scope and acceptance checks. If there
is a to-do, send its ID with `send_message`. Assign separate files when
workers edit in parallel.

Continue independent work while workers run. Collect and verify their
results before integrating them or reporting completion.

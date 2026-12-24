# Office

Office is a pixel-art room that will show agents at work. It is a hot-reload
module in `modules/office/`. This version draws the room and a preview of the
eight employees at their desks. The employees are not connected to agents yet.

```fish
nix develop --command make run-office
```

`make office-register` prints the registration command for a loader that
already runs.

## Room

The room is 30 x 16 tiles of 32 x 32 pixels. It uses the largest whole-number
scale that fits the window and stays centered. There is no pan. A window
smaller than 960 x 512 shows the center of the room at 1x.

`office_map.c` is the source for the prop positions, the blocked tiles, and
the spots where agents stand or sit. It also converts screen points to tiles
and props. Hover a prop to highlight it. Click to log the tile and prop.

## Art

`modules/office/gen_assets.py` draws all files in `assets/office/`. It needs
only the Python standard library. Edit the script, not the PNG files.

```fish
make office-assets
python3 modules/office/gen_assets.py --check
```

The loader watches the PNG files, so new art appears in the open window.
Restart the loader after you add a file, because the watch list is fixed at
registration. Image sizes and frame order must match `office_map.h` and the
sheet table in `office.c`. A missing image or a wrong size is an error.

Each employee sheet has four frames per row. The rows are walk, idle, and talk
(down, left, right, up for each), then type.

## Agents

The agent manager in `modules/agent/` has the functions that connect agents to
the room.

### Open an Office

Call `agent_office_open(resources, folder)` instead of `agent_namespaces_open`.
The other `agent_namespaces_*` functions work in the same way. An Office has
one folder. It has no Clanker agent, no folder list, and no browser review.
Commands that add, close, move, or fold a folder return an error.

State is in `$XDG_STATE_HOME/clanker-office/<key>/`. The key is the SHA-256 of
the folder path. Clanker uses `$XDG_STATE_HOME/clanker/`, so both can have the
same folder open. They do not share agents, chats, or to-dos. Only one Office
can have a folder open at a time.

### Who can talk to whom

An agent without a parent is a boss. `send_message` works only between:

- an agent and its parent
- an agent and its children
- agents with the same parent

Two bosses do not have the same parent, so they cannot message each other. The
MCP instructions tell the agents about this rule. `list_agents` shows all
agents.

To change who an agent reports to, set `set_parent` and `parent_id` in an
`AGENT_CREATE` or `AGENT_EDIT` request. A zero `parent_id` makes the agent a
boss. This does not restart the CLI, and it also works during a turn. The
manager rejects an unknown parent and a change that makes a cycle. Clanker
rejects `set_parent`.

### Activity events

`agent_namespaces_events` returns what the agents did since the last call,
oldest first. Call it in each frame, after `agent_namespaces_tick`.

| Event | Cause |
| --- | --- |
| `AGENT_EVENT_TODO` | Any to-do tool, also one that only reads |
| `AGENT_EVENT_PEER_MSG` | `send_message`. `target` is the recipient. |
| `AGENT_EVENT_BACKGROUND` | Any background job tool |
| `AGENT_EVENT_ATTACH_PREVIEW` | `attach_files` or `preview_file` |
| `AGENT_EVENT_ASK_USER` | `ask_user` |
| `AGENT_EVENT_WORK_TOOL` | The start of a tool of the harness, such as `bash` |

A rejected Clanker tool call makes no event. The manager keeps 256 events. If
nobody reads them in time, it drops the oldest ones and reports how many. Use
the agent summaries for the current state: events are not saved, and they show
only what happened.

## Test

```fish
python3 tests/test_office_room.py
nix develop .#ci --command env TMPDIR=/tmp python3 tests/test_office.py
```

The first test checks the room. The second test checks the agent functions.

For the room test, set `OFFICE_SCREENSHOT_DIR` to a folder to save 1x and 2x screenshots. This
needs ImageMagick.

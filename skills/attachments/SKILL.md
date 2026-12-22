---
name: attachments
description: Reference for Clanker's file attachment and inline preview MCP tools.
---

# Attachments

Clanker can display local files directly in the chat transcript using
compact expandable chips or a large inline preview. Supported files
include images, videos, Markdown documents, source files, and plain
text.

## MCP tools

- `attach_files`: Accepts a `paths` array (1 to 16 file paths) and
  presents them as compact, expandable attachment chips in the caller's
  chat. Good for supporting artifacts, reports, multiple images, or
  deliverables.
- `preview_file`: Accepts a single `path` and renders it as a large
  inline preview in the caller's chat. Good when a single image, render,
  or visual artifact is the focal point of the reply.

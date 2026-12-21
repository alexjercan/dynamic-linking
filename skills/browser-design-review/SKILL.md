---
name: browser-design-review
description: Open HTML in Clanker and handle feedback anchored to a preview revision.
---

# Browser design review

Call `open_file` with the workspace path of the HTML file you want the
user to review. The browser tab can then refresh as that file changes.
End the turn after opening it so the user can send feedback.

- **Planner:** Open an existing design when asked. Inspect the selected
  element or text in context and propose the change. Create to-dos only
  when the user asks to track comments for that review. Include the
  full comment verbatim, file path, revision, target, and a browser
  acceptance check.
- **Worker:** Open the HTML for requested review or visual handoff. On
  feedback, use the revision and target to locate the change. Edit the
  same file, verify the result, and explain what changed.

Page scripts run in the review. A target describes the live page, so a
script may have created that element. Search the scripts if the HTML does
not contain it. Use relative URLs for workspace assets.

If the reviewed target has changed and you cannot identify it reliably,
ask the user to confirm it. To route later feedback directly to a
worker, have that worker open the same HTML from its own session.

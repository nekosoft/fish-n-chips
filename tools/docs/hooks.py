"""MkDocs hook: expand include blocks in docs/ pages.

Pages that show a file from elsewhere in the repo (the changelog, README
sections, the signature catalogue) wrap a short pointer in an include block:

    <!-- include "README.md:limits" -->
    *What it can't see is in the [README](../README.md#what-it-cant-see).*
    <!-- /include -->

GitHub hides the comments, so the page reads as a link to the real file.
When the site is built, the whole block becomes a pymdownx.snippets line
(--8<-- "README.md:limits") and the file's content is included instead.
"""

from __future__ import annotations

import re

BLOCK = re.compile(r'^<!-- include "([^"]+)" -->\n.*?^<!-- /include -->$', re.S | re.M)


def on_page_markdown(markdown: str, page, config, files) -> str:
    return BLOCK.sub(lambda m: f'--8<-- "{m.group(1)}"', markdown)

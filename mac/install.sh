#!/bin/sh
# MCPWatch set-up for this Mac, step by step (asks before every change). See common/mcpwatch_setup.py.
exec /usr/bin/python3 -I "$(dirname "$0")/../common/mcpwatch_setup.py" install "$@"

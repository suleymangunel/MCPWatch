#!/bin/sh
# Takes the MCPWatch set-up back out of this Mac (asks before every change). See common/mcpwatch_setup.py.
exec /usr/bin/python3 -I "$(dirname "$0")/../common/mcpwatch_setup.py" uninstall "$@"

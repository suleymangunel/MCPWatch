#!/bin/sh
# Takes the MCPWatch set-up back out of this Mac (asks before every change). See mac/mcpwatch_setup.py.
exec /usr/bin/python3 -I "$(dirname "$0")/mcpwatch_setup.py" uninstall "$@"

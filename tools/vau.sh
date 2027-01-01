#!/bin/bash
# Runs the Vita bridge client (installed by the TDU project, used read-only) from WSL.
export VITA_AGENT_CONFIG_DIR="$HOME/vau-config" PYTHONDONTWRITEBYTECODE=1
cd "$HOME/vita-agent-use" || exit 1
exec "$HOME/vau-venv/bin/python" client/vita_agent.py "$@"

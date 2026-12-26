#!/bin/sh
here=$(dirname -- "$(readlink -f -- "$0")")
case "${1:-}" in
--settings | --notes)
    # 用系统自带的 Python 启动，避免受 conda 等环境影响。
    exec /usr/bin/python3 -c 'import runpy, sys
sys.path[0] = sys.argv.pop(1)
runpy.run_module("mouselogi", run_name="__main__", alter_sys=True)' "$here" "$@" ;;
"" | --background) exec "$here/mouselogi-tray" "$@" ;;
*) exec "$here/mouselogi-engine" "$@" ;;
esac

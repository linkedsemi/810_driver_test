#!/usr/bin/env bash
# Two-way session sync dispatcher.
#   (no args) | both  -> backup, then restore (restore is no-clobber by default)
#   backup            -> home  -> backup
#   restore           -> backup -> home
# Flags are forwarded; see backup.sh / restore.sh for semantics.

set -euo pipefail

source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/_common.sh"

usage() {
    cat <<EOF
Usage: sync.sh [backup|restore|both] [--session <SID>] [--force] [--dry-run] [-h|--help]

  (no args)        same as 'both'
  backup           home -> backup (backup side is replaced, home untouched)
  restore          backup -> home (no-clobber unless --force)
  --session <SID>  scope to one session id
  --force          forward to restore (snapshot is taken first)
  --dry-run        print actions, copy nothing
  -h, --help       show this help

Backup root : ${SESSION_BACKUP_ROOT}
EOF
}

mode=""
passthru=()
while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --dry-run|--force) passthru+=("$1"); shift ;;
        --session)
            [ $# -ge 2 ] && [ -n "${2:-}" ] || { log "error: --session needs a SID"; exit 2; }
            passthru+=(--session "$2"); shift 2 ;;
        --session=*)
            passthru+=("$1"); shift ;;
        backup|restore|both)
            [ -z "$mode" ] || { log "error: mode already set to '$mode'"; exit 2; }
            mode="$1"; shift ;;
        *) log "error: unknown argument '$1'"; usage; exit 2 ;;
    esac
done
mode="${mode:-both}"

run_backup() { bash "$SCRIPT_DIR/backup.sh" ${passthru[@]+"${passthru[@]}"}; }
run_restore() { bash "$SCRIPT_DIR/restore.sh" ${passthru[@]+"${passthru[@]}"}; }

case "$mode" in
    backup)  run_backup ;;
    restore) run_restore ;;
    both)    run_backup; run_restore ;;
esac

log "done"

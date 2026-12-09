#!/usr/bin/env bash
# Restore: backup root -> home session cache.
#
# Safety model:
#   default      no-clobber (cp -n): existing home files are kept.
#   --force      overwrite; a timestamped snapshot of the affected home project
#                dirs is written under <backup>/.pre-restore/<ts>/ first.
#   --dry-run    print actions, copy nothing.
# This script never deletes anything.

set -euo pipefail

source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/_common.sh"

usage() {
    cat <<EOF
Usage: restore.sh [--session <SID>] [--force] [--dry-run] [-h|--help]

  (no args)         restore every matching project dir; keep existing home files.
  --session <SID>   restore only <SID>.jsonl and <SID>/.
  --force           overwrite home files (snapshot is taken first).
  --dry-run         print actions, copy nothing.
  -h, --help        show this help.

Backup root : ${SESSION_BACKUP_ROOT}
Project glob: *${SESSION_PROJECT_FILTER}*
EOF
}

session_sid=""
force=0
while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --dry-run) DRY_RUN=1; shift ;;
        --force) force=1; shift ;;
        --session)
            [ $# -ge 2 ] && [ -n "${2:-}" ] || { log "error: --session needs a SID"; exit 2; }
            session_sid="$2"; shift 2 ;;
        --session=*)
            session_sid="${1#--session=}"
            [ -n "$session_sid" ] || { log "error: --session needs a SID"; exit 2; }
            shift ;;
        *) log "error: unknown argument '$1'"; usage; exit 2 ;;
    esac
done

TS="$(date +%Y%m%d-%H%M%S)"

snapshot_home_project() {
    local label="$1" home_slug="$2"
    [ -d "$home_slug" ] || return 0
    local snap_dir="$SESSION_BACKUP_ROOT/.pre-restore/$TS/$label"
    ensure_dir "$snap_dir"
    run_cp -rfp "$home_slug" "$snap_dir/"
    log "  snapshot: ${home_slug} -> ${snap_dir}/"
}

restore_bulk_backend() {
    local label="$1" repo="$2" home="$3"
    local restored=0 slug name
    if [ ! -d "$repo" ]; then
        log "  ${label}: backup dir missing (${repo}), skipped"
        return 1
    fi
    ensure_dir "$home"
    for slug in "$repo"/*; do
        [ -d "$slug" ] || continue
        name="$(basename "$slug")"
        if [ "$force" -eq 1 ]; then
            snapshot_home_project "$label" "$home/$name"
            run_cp -rf "$slug" "$home/"
            log "  ${label}: ${slug} -> ${home}/  (cp -rf, force)"
        else
            run_cp -rn "$slug" "$home/"
            log "  ${label}: ${slug} -> ${home}/  (cp -rn, no-clobber)"
        fi
        restored=$((restored + 1))
    done
    [ "$restored" -gt 0 ] || log "  ${label}: nothing to restore under ${repo}"
    [ "$restored" -gt 0 ]
}

restore_one_session() {
    local label="$1" repo="$2" home="$3" sid="$4"
    local hit=0 slug name
    [ -d "$repo" ] || return 1
    for slug in "$repo"/*; do
        [ -d "$slug" ] || continue
        name="$(basename "$slug")"
        if [ -f "${slug}/${sid}.jsonl" ]; then
            ensure_dir "$home/$name"
            if [ "$force" -eq 1 ]; then
                snapshot_home_project "$label" "$home/$name"
                run_cp -rf "${slug}/${sid}.jsonl" "$home/$name/"
            else
                run_cp -rn "${slug}/${sid}.jsonl" "$home/$name/"
            fi
            log "  ${label}: ${slug}/${sid}.jsonl -> ${home}/${name}/"
            hit=1
        fi
        if [ -d "${slug}/${sid}" ]; then
            ensure_dir "$home/$name"
            if [ "$force" -eq 1 ]; then
                snapshot_home_project "$label" "$home/$name"
                run_cp -rf "${slug}/${sid}" "$home/$name/"
            else
                run_cp -rn "${slug}/${sid}" "$home/$name/"
            fi
            log "  ${label}: ${slug}/${sid}/ -> ${home}/${name}/"
            hit=1
        fi
    done
    [ "$hit" -eq 1 ]
}

if [ -n "$session_sid" ]; then
    log "restore: backup -> home  (user=${USER_NAME}, session=${session_sid}, force=${force}, dry_run=${DRY_RUN})"
    restore_one_session "claude  " "$CLAUDE_REPO" "$CLAUDE_HOME" "$session_sid" || log "  claude  : session ${session_sid} not found"
    restore_one_session "qodercli" "$QODER_REPO" "$QODER_HOME" "$session_sid" || log "  qodercli: session ${session_sid} not found"
else
    log "restore: backup -> home  (user=${USER_NAME}, force=${force}, dry_run=${DRY_RUN})"
    restore_bulk_backend "claude  " "$CLAUDE_REPO" "$CLAUDE_HOME" || true
    restore_bulk_backend "qodercli" "$QODER_REPO" "$QODER_HOME" || true
fi

log "restore: done"

#!/usr/bin/env bash
# Backup: home session cache -> dedicated backup root.
# Existing files in the backup are replaced (cp -rfp); the home cache is never
# modified. Missing backends / projects are logged and tolerated.

set -euo pipefail

source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/_common.sh"

usage() {
    cat <<EOF
Usage: backup.sh [--session <SID>] [--dry-run] [-h|--help]

  (no args)         mirror every matching project dir from home -> backup.
  --session <SID>   mirror only <SID>.jsonl and <SID>/ (per backend).
  --dry-run         print actions, copy nothing.
  -h, --help        show this help.

Backup root : ${SESSION_BACKUP_ROOT}
Project glob: *${SESSION_PROJECT_FILTER}*
EOF
}

session_sid=""
while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --dry-run) DRY_RUN=1; shift ;;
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

backup_bulk_backend() {
    local label="$1" home="$2" dest="$3"
    local copied=0 slug
    if [ ! -d "$home" ]; then
        log "  ${label}: home dir missing (${home}), skipped"
        return 1
    fi
    for slug in "$home"/*"$SESSION_PROJECT_FILTER"*; do
        [ -d "$slug" ] || continue
        ensure_dir "$dest"
        run_cp -rfp "$slug" "$dest/"
        log "  ${label}: ${slug} -> ${dest}/  (cp -rfp)"
        copied=$((copied + 1))
    done
    [ "$copied" -gt 0 ] || log "  ${label}: no project dirs matching *${SESSION_PROJECT_FILTER}*"
    [ "$copied" -gt 0 ]
}

backup_one_session() {
    local label="$1" home="$2" dest="$3" sid="$4"
    local hit=0 slug name
    [ -d "$home" ] || return 1
    for slug in "$home"/*"$SESSION_PROJECT_FILTER"*; do
        [ -d "$slug" ] || continue
        name="$(basename "$slug")"
        if [ -f "${slug}/${sid}.jsonl" ]; then
            ensure_dir "$dest/$name"
            run_cp -rfp "${slug}/${sid}.jsonl" "$dest/$name/"
            log "  ${label}: ${slug}/${sid}.jsonl -> ${dest}/${name}/"
            hit=1
        fi
        if [ -d "${slug}/${sid}" ]; then
            ensure_dir "$dest/$name"
            run_cp -rfp "${slug}/${sid}" "$dest/$name/"
            log "  ${label}: ${slug}/${sid}/ -> ${dest}/${name}/"
            hit=1
        fi
    done
    [ "$hit" -eq 1 ]
}

if [ -n "$session_sid" ]; then
    log "backup: home -> backup  (user=${USER_NAME}, session=${session_sid}, dry_run=${DRY_RUN})"
    claude_hit=0; qoder_hit=0
    backup_one_session "claude  " "$CLAUDE_HOME" "$CLAUDE_REPO" "$session_sid" && claude_hit=1 || log "  claude  : session ${session_sid} not found"
    backup_one_session "qodercli" "$QODER_HOME" "$QODER_REPO" "$session_sid" && qoder_hit=1 || log "  qodercli: session ${session_sid} not found"
    if [ "$claude_hit" -eq 0 ] && [ "$qoder_hit" -eq 0 ]; then
        log "error: session ${session_sid} not found in any matching backend"
        exit 1
    fi
else
    log "backup: home -> backup  (user=${USER_NAME}, dry_run=${DRY_RUN})"
    backup_bulk_backend "claude  " "$CLAUDE_HOME" "$CLAUDE_REPO" || true
    backup_bulk_backend "qodercli" "$QODER_HOME" "$QODER_REPO" || true
fi

log "backup: done"

#!/usr/bin/env bash
# Shared config and helpers for the session-sync skill.
# Sourced by backup.sh / restore.sh / sync.sh.

USER_NAME="${USER_NAME:-${USER:-$(whoami)}}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Backup root: explicit env > PROJECT_ROOT > home. Never inside the skill library.
SESSION_BACKUP_ROOT="${SESSION_BACKUP_ROOT:-${PROJECT_ROOT:-$HOME}/.session-backup}"
CLAUDE_HOME="${CLAUDE_HOME:-$HOME/.claude/projects}"
QODER_HOME="${QODER_HOME:-$HOME/.qoder/projects}"

# Only project dirs whose name contains this substring are synced.
# e.g. "zephyr4-0" matches ~/.claude/projects/d--zephyr4-0
SESSION_PROJECT_FILTER="${SESSION_PROJECT_FILTER:-zephyr4-0}"

DRY_RUN="${DRY_RUN:-0}"

CLAUDE_REPO="$SESSION_BACKUP_ROOT/$USER_NAME/claude"
QODER_REPO="$SESSION_BACKUP_ROOT/$USER_NAME/qodercli"

log() { printf '[session-sync] %s\n' "$*"; }

ensure_dir() {
    local d="${1:-}"
    if [ -z "$d" ]; then
        log "refusing to create an empty path"
        return 1
    fi
    mkdir -p "$d"
}

has_glob_match() {
    local pattern="${1:-}"
    [ -n "$pattern" ] || return 1
    compgen -G "$pattern" > /dev/null
}

run_cp() {
    if [ "$DRY_RUN" = "1" ]; then
        log "[dry-run] cp $*"
    else
        cp "$@"
    fi
}

# Refuse obviously unsafe backup roots.
guard_root() {
    case "$SESSION_BACKUP_ROOT" in
        ""|"/"|"/d"|"/c"|"/mnt"|"$HOME")
            log "error: unsafe SESSION_BACKUP_ROOT='$SESSION_BACKUP_ROOT'"
            log "       set it to a dedicated directory, e.g. D:/zephyr4_0/.session-backup"
            exit 2
            ;;
    esac
}
guard_root

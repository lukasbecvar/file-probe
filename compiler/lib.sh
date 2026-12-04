#!/usr/bin/env bash
# Shared output helpers for build.sh / clean.sh (sourced, not executed).

if [[ -t 1 && -z "${NO_COLOR:-}" && "${TERM:-}" != "dumb" ]]; then
    C_RESET=$'\033[0m'; C_BOLD=$'\033[1m'; C_DIM=$'\033[2m'
    C_RED=$'\033[31m'; C_GREEN=$'\033[32m'; C_YELLOW=$'\033[33m'
    C_BLUE=$'\033[34m'; C_MAGENTA=$'\033[35m'; C_CYAN=$'\033[36m'
    FANCY=1
else
    C_RESET=""; C_BOLD=""; C_DIM=""; C_RED=""; C_GREEN=""; C_YELLOW=""
    C_BLUE=""; C_MAGENTA=""; C_CYAN=""
    FANCY=0
fi

VERBOSE="${VERBOSE:-0}"
STEP_INDEX=0
STEP_TOTAL="${STEP_TOTAL:-0}"

banner() {
    local title="$1" subtitle="${2:-}"
    local line="────────────────────────────────────────────────────"
    echo
    echo "${C_CYAN}${C_BOLD}  ${title}${C_RESET}"
    [[ -n "$subtitle" ]] && echo "  ${C_DIM}${subtitle}${C_RESET}"
    echo "${C_CYAN}  ${line}${C_RESET}"
}

info() { echo "  ${C_BLUE}•${C_RESET} $*"; }
detail() { printf "  ${C_DIM}%-12s${C_RESET} %s\n" "$1" "$2"; }
warn() { echo "  ${C_YELLOW}!${C_RESET} $*"; }
success() { echo "  ${C_GREEN}${C_BOLD}✔${C_RESET} ${C_BOLD}$*${C_RESET}"; }
fail() { echo "  ${C_RED}${C_BOLD}✖ $*${C_RESET}" >&2; }

elapsed() {
    local start="$1" end
    end="$(date +%s.%N)"
    awk -v s="$start" -v e="$end" 'BEGIN { d = e - s; if (d < 60) printf "%.1fs", d; else printf "%dm %02ds", d / 60, d % 60 }'
}

# run_step "Description" command args...
# Runs the command with output captured to a log; shows a spinner and the duration.
# On failure prints the last lines of the log and exits.
run_step() {
    local description="$1"; shift
    STEP_INDEX=$((STEP_INDEX + 1))
    local counter="${C_MAGENTA}[${STEP_INDEX}/${STEP_TOTAL}]${C_RESET}"
    local start log status
    start="$(date +%s.%N)"
    log="$(mktemp -t file-probe-build.XXXXXX)"
    LAST_LOG="$log"

    if [[ "$VERBOSE" == "1" || "$FANCY" == "0" ]]; then
        echo "  ${counter} ${description}"
        if [[ "$VERBOSE" == "1" ]]; then
            "$@" 2>&1 | tee "$log"; status=${PIPESTATUS[0]}
        else
            "$@" >"$log" 2>&1; status=$?
        fi
    else
        "$@" >"$log" 2>&1 &
        local pid=$! frames='⠋⠙⠹⠸⠼⠴⠦⠧⠇⠏' i=0
        tput civis 2>/dev/null || true
        while kill -0 "$pid" 2>/dev/null; do
            printf "\r  %s %s%s%s %s%s%s " "$counter" "$C_CYAN" "${frames:i++%10:1}" "$C_RESET" "$description" "$C_DIM" "$(elapsed "$start")$C_RESET"
            sleep 0.1
        done
        wait "$pid"; status=$?
        tput cnorm 2>/dev/null || true
        printf "\r\033[2K"
    fi

    if [[ $status -eq 0 ]]; then
        echo "  ${counter} ${C_GREEN}✔${C_RESET} ${description} ${C_DIM}($(elapsed "$start"))${C_RESET}"
    else
        echo "  ${counter} ${C_RED}✖ ${description} failed${C_RESET} ${C_DIM}($(elapsed "$start"))${C_RESET}"
        echo
        echo "  ${C_DIM}── last lines of the log ($log) ──${C_RESET}"
        tail -n 30 "$log" | sed 's/^/    /'
        echo
        fail "Build failed."
        exit "$status"
    fi
}

human_size() {
    local bytes="$1"
    awk -v b="$bytes" 'BEGIN { split("B KiB MiB GiB", u); i = 1; while (b >= 1024 && i < 4) { b /= 1024; i++ } printf (i == 1 ? "%d %s" : "%.1f %s"), b, u[i] }'
}

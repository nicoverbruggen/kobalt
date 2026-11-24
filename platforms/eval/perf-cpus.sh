#!/bin/sh
# Pin a Linux benchmark before it starts workers. With no command, print
# the effective CPU list for the evaluation record.
set -eu
pid=$$
if [ "${1:-}" = --pin-parent ]; then
    pid=$PPID
    shift
fi
allowed() { awk '/^Cpus_allowed_list:/ {print $2}' "/proc/$pid/status"; }
available=$(allowed)
requested=${KOBALT_PERF_CPUS:-${available%%[-,]*}}
# Linux may silently discard unavailable CPUs. Check every requested range
# against the inherited mask, including when the host gives us a sparse set.
contains_request() {
    awk -v request="$requested" -v mask="$1" 'BEGIN {
        n = split(mask, allowed, ",")
        m = split(request, ranges, ",")
        if (!m) exit 1
        for (i = 1; i <= m; i++) {
            if (ranges[i] !~ /^[0-9]+(-[0-9]+)?$/) exit 1
            k = split(ranges[i], r, "-")
            end = r[k] + 0
            if (r[1]+0 > end) exit 1
            for (j = 1; j <= n; j++) {
                k = split(allowed[j], a, "-")
                if (r[1]+0 >= a[1]+0 && end <= a[k]+0) break
            }
            if (j > n) exit 1
        }
    }'
}
if ! contains_request "$available"; then
    echo "Requested benchmark CPUs '$requested' are invalid or outside '$available'" >&2
    exit 1
fi
taskset -apc "$requested" "$pid" >/dev/null
effective=$(allowed)
contains_request "$effective" || { echo "Kernel applied only CPUs $effective" >&2; exit 1; }
if [ "$#" -eq 0 ]; then
    echo "$effective"
else
    export KOBALT_PERF_CPUS="$effective"
    exec "$@"
fi

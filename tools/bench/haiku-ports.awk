# One or more Haiku listport snapshots on stdin. Keep the team IDs but
# omit command lines and port names (which can contain window titles).
BEGIN {
    OFS = "\t"
    print "sample", "used", "limit", "team", "ports", "reply_ports", "queued"
}

function finish() {
    if (team != "" && count)
        print sample, used, limit, team, count, replies, queued
    team = ""
    count = replies = queued = 0
}

/^port: total:/ {
    finish()
    fflush()
    ++sample
    gsub(/,/, "")
    limit = $3
    used = $5
    next
}

/^TEAM +[0-9]+ / {
    finish()
    team = $2
    next
}

team && /^ *[0-9]+ +/ {
    ++count
    if ($2 ~ /^tmp_rport[012]?$/ || $2 == "tmp_reply_port")
        ++replies
    queued += $NF
}

END { finish() }

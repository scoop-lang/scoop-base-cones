FROM ubuntu:26.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    cups-daemon cups-client cups-filters cups-server-common libcups2-dev gcc libc6-dev \
    ghostscript poppler-utils python3
WORKDIR /probe
COPY . .
RUN cc -std=c11 -Wall -Wextra -Werror capture.c -lcups -o capture \
    && mkdir -p /run/cups /tmp/scoop-fixture \
    && chown lp:lp /tmp/scoop-fixture \
    && sed '/^Listen /d; /^Port /d; /^Browsing /d' /etc/cups/cupsd.conf > /etc/cups/scoop.conf \
    && printf '\nBrowsing No\nListen /run/cups/scoop.sock\n' >> /etc/cups/scoop.conf \
    && printf '%s\n' '#!/bin/sh' 'set -eu' '[ "$#" -gt 0 ] || exit 0' \
       'if [ -n "${6:-}" ]; then cat "$6"; else cat; fi > "/tmp/scoop-fixture/$1.pdf"' \
       > /usr/lib/cups/backend/scoopfixture \
    && chmod 755 /usr/lib/cups/backend/scoopfixture
ENV CUPS_SERVER=/run/cups/scoop.sock
ENTRYPOINT ["python3", "/probe/check.py"]

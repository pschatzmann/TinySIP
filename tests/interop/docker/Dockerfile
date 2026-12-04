# Third-party SIP software for the TinySIP interop tests:
#  - kamailio: a production SIP server, used as registrar and proxy
#  - sipsak:   a command line SIP client, used against TinySIP's server
FROM debian:bookworm
RUN apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      kamailio sipsak \
 && rm -rf /var/lib/apt/lists/*
COPY kamailio.cfg /etc/kamailio/kamailio.cfg
RUN mkdir -p /run/kamailio
# foreground, one process, errors and info on stderr
ENTRYPOINT ["kamailio", "-DD", "-E", "-n", "1", "-f", "/etc/kamailio/kamailio.cfg", "-m", "16", "-M", "4"]

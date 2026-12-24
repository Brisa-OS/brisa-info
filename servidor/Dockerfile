# Brisa Info — servidor (tempo, notícias, câmbio, rádio e podcasts). 21/12/2026.
FROM debian:trixie-slim
ENV DEBIAN_FRONTEND=noninteractive PYTHONUNBUFFERED=1
RUN apt-get update && apt-get install -y --no-install-recommends python3 ffmpeg ca-certificates tini \
    && rm -rf /var/lib/apt/lists/* \
    && useradd -m -u 1000 info && install -d -o info /dados
COPY info-servidor.py /app/
USER info
VOLUME /dados
EXPOSE 8099
ENTRYPOINT ["/usr/bin/tini", "--"]
CMD ["python3", "/app/info-servidor.py"]

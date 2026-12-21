# Linux with the disk tools for the synthetic drive tests (tools/drive-tests.sh).
FROM ubuntu:24.04
RUN apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
      build-essential ntfs-3g exfatprogs dosfstools fdisk gdisk python3 >/dev/null && rm -rf /var/lib/apt/lists/*

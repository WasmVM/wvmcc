# CI image for wvmcc's GitLab pipeline (.gitlab-ci.yml, `default.image`).
#
# It carries the apt toolchain every job used to install in before_script, so
# a pipeline no longer depends on the Ubuntu package mirrors being reachable
# (pipeline 2826 failed in all three later stages on `apt-get` alone). WasmVM is
# NOT baked in: jobs still build it from source on a cache miss.
#
# Built and pushed by the `ci-image` job when this file changes. Whenever you
# edit it, also bump CI_IMAGE_TAG in .gitlab-ci.yml, so an MR's rebuild never
# overwrites the image that master's pipelines run on.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        gcc g++ cmake ninja-build binutils git ca-certificates \
 && rm -rf /var/lib/apt/lists/*

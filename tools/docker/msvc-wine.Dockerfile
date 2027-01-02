# The build environment of jetio for Windows on Linux: MSVC under Wine, set up by
# https://github.com/mstorsjo/msvc-wine. The build context is tools/ (see jetio-dev).
# MSVC and the Windows SDK are not redistributable: do not push this image to a public registry.
FROM ubuntu:26.04

# "yes" accepts the license terms of the Visual Studio Build Tools, https://go.microsoft.com/fwlink/?LinkId=2086102
ARG MSVC_ACCEPT_LICENSE=no
# The toolset and SDK of the windows-2025 runners of CI
ARG MSVC_VERSION=14.52
ARG SDK_VERSION=10.0.26100
ARG MSVC_WINE_COMMIT=38ecd7f1e1d8a0d247e68e1c35499ae089b4fe02

RUN test "$MSVC_ACCEPT_LICENSE" = yes || { echo "the Microsoft license is not accepted" >&2; exit 1; }

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates git python3 msitools winbind wine wine64 cmake ninja-build \
    && rm -rf /var/lib/apt/lists/*

RUN git clone -q https://github.com/mstorsjo/msvc-wine /tmp/msvc-wine \
    && cd /tmp/msvc-wine \
    && git checkout -q "$MSVC_WINE_COMMIT" \
    && PYTHONUNBUFFERED=1 ./vsdownload.py --accept-license --dest /opt/msvc \
        --msvc-version "$MSVC_VERSION" --sdk-version "$SDK_VERSION" --architecture x64 --with-llvm \
    && ./install.sh /opt/msvc \
    && for tool in clang-cl clang-scan-deps lld-link llvm-lib; do \
        sed "s|\"\$BINDIR\"/cl.exe|\"\$BASE_UNIX/VC/Tools/Llvm/x64/bin/$tool.exe\"|" \
            /opt/msvc/bin/x64/cl > "/opt/msvc/bin/x64/$tool" \
        && chmod +x "/opt/msvc/bin/x64/$tool" \
        && test -f "/opt/msvc/VC/Tools/Llvm/x64/bin/$tool.exe" || exit 1; \
    done \
    && cd / && rm -rf /tmp/msvc-wine /root/.wine /root/.cache

COPY docker/msvc-wine-entry.sh /usr/local/bin/jetio-wine-env
COPY docker/msvc-wine-run.sh /usr/local/bin/jetio-wine-run
ENV PATH="/opt/msvc/bin/x64:$PATH"
ENTRYPOINT ["/usr/local/bin/jetio-wine-env"]

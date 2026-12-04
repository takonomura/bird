FROM docker.io/library/debian:trixie-slim AS build

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        autoconf bison build-essential flex libncurses-dev libreadline-dev ncurses-base \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY aclocal.m4 configure.ac Makefile.in VERSION ./
COPY client/ client/
COPY conf/ conf/
COPY doc/Makefile doc/bird.conf.example doc/
COPY filter/ filter/
COPY gitlab/Makefile gitlab/
COPY lib/ lib/
COPY nest/ nest/
COPY proto/ proto/
COPY sysdep/ sysdep/
COPY test/ test/
COPY tools/ tools/

RUN autoreconf \
    && ./configure --prefix=/usr --sysconfdir=/etc/bird --runstatedir=/run/bird --disable-libssh \
    && make -j"$(nproc)" \
    && make install DESTDIR=/out INSTALL_PROGRAM='install -s' \
    && rm /out/etc/bird/bird.conf

RUN set -eu; \
    libdir="/usr/lib/$(gcc -print-multiarch)"; \
    install -D -m 0644 "$libdir/libreadline.so.8" "/out$libdir/libreadline.so.8"; \
    install -D -m 0644 "$libdir/libtinfo.so.6" "/out$libdir/libtinfo.so.6"; \
    mkdir -p /out/usr/share; \
    cp -a /usr/share/terminfo /out/usr/share/

FROM gcr.io/distroless/base-nossl-debian13:latest
COPY --from=build /out/ /
ENTRYPOINT ["/usr/sbin/bird"]
CMD ["-f"]

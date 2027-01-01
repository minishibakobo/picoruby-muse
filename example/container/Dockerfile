# ESP-IDF's own image, and what the build of PicoRuby needs beside it. env.sh has the version of ESP-IDF.
ARG IDF_IMAGE
FROM ${IDF_IMAGE}

ARG RUBY_VERSION=4.0.10
ADD --checksum=sha256:b53eef3371fa5d3e3b74340edcd015f06d5d8853968d4e539a5264fce41ed9f1 \
  https://cache.ruby-lang.org/pub/ruby/4.0/ruby-${RUBY_VERSION}.tar.gz /tmp/ruby.tar.gz
RUN apt-get update \
  && apt-get install -y --no-install-recommends libssl-dev libyaml-dev zlib1g-dev \
  && rm -rf /var/lib/apt/lists/* \
  && mkdir /tmp/ruby && tar -xzf /tmp/ruby.tar.gz -C /tmp/ruby --strip-components=1 \
  && cd /tmp/ruby && ./configure --disable-install-doc --prefix=/opt/ruby && make -j"$(nproc)" && make install \
  && cd / && rm -rf /tmp/ruby /tmp/ruby.tar.gz
# The sources come from your computer, where they have another owner.
RUN git config --system --add safe.directory '*'

ENV RUBY=/opt/ruby/bin/ruby IDF_EXPORT=/opt/esp/idf/export.sh
ENTRYPOINT []

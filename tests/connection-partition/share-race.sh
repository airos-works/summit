#!/bin/bash
# share-race.sh CURL_SOURCE BUILD_DIR [SECONDS]: builds libcurl (the release the
# engine ships: airos-ci's deps/recipes/curl.sh) with ThreadSanitizer and runs
# share-race.c in its three modes. "worker" and "own" must report no race;
# "shared" is what Summit must not do. On Linux; needs cmake, gcc and OpenSSL's
# headers (CMAKE_ARGS and CFLAGS may name them elsewhere).
set -euo pipefail
source=$(realpath "$1"); mkdir -p "$2"; build=$(realpath "$2"); seconds=${3:-20}
here=$(cd "$(dirname "$0")" && pwd)
flags="-g -fsanitize=thread -fno-omit-frame-pointer ${CFLAGS:-}"
if [[ ! -e $build/share-race ]]; then
	# shellcheck disable=SC2086
	env -u CFLAGS cmake -S "$source" -B "$build" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_FLAGS="$flags" \
		-DBUILD_CURL_EXE=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF -DCURL_USE_LIBPSL=OFF \
		-DCURL_ZLIB=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -DUSE_LIBIDN2=OFF -DCURL_USE_LIBSSH2=OFF \
		-DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF ${CMAKE_ARGS:-} > "$build/cmake.log" 2>&1
	cmake --build "$build" -j 4 > "$build/make.log" 2>&1
	# shellcheck disable=SC2086
	gcc -O1 $flags -I"$source/include" "$here/share-race.c" "$build"/lib/libcurl*.a \
		${SSL_LIBS:--lssl -lcrypto} -lpthread -o "$build/share-race"
fi
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$build/key" -out "$build/cert" -days 3 -subj /CN=test 2> /dev/null
cat "$build/key" "$build/cert" > "$build/both.pem"
python3 "$here/share-race-server.py" "$build/both.pem" > "$build/server.log" &
server=$!; trap 'kill $server' EXIT
until grep -q ready "$build/server.log"; do kill -0 $server; sleep .2; done
declare -A pids races
for mode in shared worker own; do
	TSAN_OPTIONS=exitcode=0 "$build/share-race" $mode "$seconds" > "$build/$mode.log" 2>&1 & pids[$mode]=$!
done
status=0
for mode in shared worker own; do
	result=0; wait "${pids[$mode]}" || result=$?
	races[$mode]=$(grep -c 'WARNING: ThreadSanitizer' "$build/$mode.log" || true)
	echo "$mode: ${races[$mode]} races, exit $result; $(grep succeeded "$build/$mode.log" || echo 'did not finish')"
	[[ $mode == shared ]] || { (( result == 0 && races[$mode] == 0 )) || status=1; }
done
exit $status

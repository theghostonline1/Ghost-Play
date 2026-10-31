#!/usr/bin/env bash
# The disc libraries for the title, cross-compiled with the payload SDK into third_party/ps5:
#   libdvdcss (CSS), libdvdread + libdvdnav (DVD-Video), libudfread + libbluray (Blu-ray, no BD-J),
#   libgpg-error + libgcrypt + libaacs (AACS with the viewer's own KEYDB.cfg; no keys ship).
# FFmpeg's dvdvideo demuxer and bluray protocol sit on top (scripts/build-avformat.sh).
#
#   PS5_PAYLOAD_SDK=$HOME/ps5sdk/opt/ps5-payload-sdk scripts/build-disc-libs.sh [library...]
# Sources are fetched into DISC_SRC (default: build-disc); VideoLAN's are checked against the .sha512 or
# .sha256 published beside each tarball.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK}"
OUT="${HERE}/third_party/ps5"
WORK="${DISC_SRC:-${HERE}/build-disc}"
export LLVM_CONFIG="${LLVM_CONFIG:-/opt/homebrew/opt/llvm/bin/llvm-config}"
export PATH="${SDK}/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/bin:${PATH}"
P="${SDK}/bin/prospero-"
mkdir -p "${WORK}/src" "${OUT}/lib" "${OUT}/include"

# name version url
LIBS=(
  "libdvdcss 1.4.3 https://download.videolan.org/pub/videolan/libdvdcss/1.4.3/libdvdcss-1.4.3.tar.bz2"
  "libdvdread 6.1.3 https://download.videolan.org/pub/videolan/libdvdread/6.1.3/libdvdread-6.1.3.tar.bz2"
  "libdvdnav 6.1.1 https://download.videolan.org/pub/videolan/libdvdnav/6.1.1/libdvdnav-6.1.1.tar.bz2"
  "libudfread 1.1.2 https://download.videolan.org/pub/videolan/libudfread/libudfread-1.1.2.tar.bz2"
  "libgpg-error 1.50 https://gnupg.org/ftp/gcrypt/libgpg-error/libgpg-error-1.50.tar.bz2"
  "libgcrypt 1.10.3 https://gnupg.org/ftp/gcrypt/libgcrypt/libgcrypt-1.10.3.tar.bz2"
  "libaacs 0.11.1 https://download.videolan.org/pub/videolan/libaacs/0.11.1/libaacs-0.11.1.tar.bz2"
  "libbluray 1.3.4 https://download.videolan.org/pub/videolan/libbluray/1.3.4/libbluray-1.3.4.tar.bz2"
)

fetch() {  # name version url -> unpacked source dir
  local name=$1 version=$2 url=$3 tar="${WORK}/src/$(basename "$3")"
  if [[ ! -f "${tar}" ]]; then
    curl -sfL "${url}" -o "${tar}.part" || { echo "could not fetch ${url}" >&2; exit 1; }
    mv -f "${tar}.part" "${tar}"
  fi
  if [[ "${url}" == *videolan.org* ]]; then   # .sha512 or .sha256 beside the tarball
    local bits want got
    for bits in 512 256; do
      want=$(curl -sfL "${url}.sha${bits}" | awk '{print $1}') || want=""
      [[ -n "${want}" ]] && break
    done
    [[ -n "${want}" ]] || { echo "no published checksum for ${url}" >&2; exit 1; }
    got=$(shasum -a "${bits}" "${tar}" | awk '{print $1}')
    [[ "${want}" == "${got}" ]] || { echo "checksum mismatch: ${tar}" >&2; rm -f "${tar}"; exit 1; }
  fi
  rm -rf "${WORK}/${name}-${version}"
  tar -xjf "${tar}" -C "${WORK}"
  echo "${WORK}/${name}-${version}"
}

configure() {  # dir extra-args...
  local dir=$1; shift
  (cd "${dir}" && CC="${P}clang" CXX="${P}clang++" AR="${P}ar" RANLIB="${P}ranlib" NM="${P}nm" STRIP="${P}strip" \
     CFLAGS="-O2 -fPIC -I${OUT}/include" CPPFLAGS="-I${OUT}/include" LDFLAGS="-L${OUT}/lib" \
     PKG_CONFIG_PATH="${OUT}/lib/pkgconfig" PKG_CONFIG_LIBDIR="${OUT}/lib/pkgconfig" \
     ./configure --host=x86_64-unknown-freebsd --prefix="${OUT}" --enable-static --disable-shared \
       --disable-dependency-tracking "$@" >"${dir}.configure.log" 2>&1) \
    || { tail -30 "${dir}.configure.log"; echo "configure failed: ${dir}"; exit 1; }
  (cd "${dir}" && make -j"$(sysctl -n hw.ncpu)" >"${dir}.make.log" 2>&1 && make install >>"${dir}.make.log" 2>&1) \
    || { tail -30 "${dir}.make.log"; echo "build failed: ${dir}"; exit 1; }
}

want() { [[ $# -eq 0 ]] && return 0; local n; for n in "${ONLY[@]}"; do [[ "$n" == "$1" ]] && return 0; done; return 1; }
ONLY=("$@")

for entry in "${LIBS[@]}"; do
  read -r name version url <<<"${entry}"
  if [[ ${#ONLY[@]} -gt 0 ]] && ! want "${name}"; then continue; fi
  echo "==> ${name} ${version}"
  dir=$(fetch "${name}" "${version}" "${url}")
  case "${name}" in
    libdvdcss)  configure "${dir}" ;;
    libdvdread) # No fstab on the console (and no getfsfile in its libc): a folder is read as files.
                sed -i '' 's/fe = getfsfile( path_copy )/fe = NULL/' "${dir}/src/dvd_reader.c"
                configure "${dir}" --with-libdvdcss ;;
    libdvdnav)  configure "${dir}" ;;
    libudfread) configure "${dir}" ;;
    libbluray)
      # A title cannot dlopen: libbluray's loader answers "libaacs" from the linked-in library instead
      # (no libbdplus, no libmmbd). No BD-J: there is no Java on the console.
      cat >"${dir}/src/file/dl_posix.c" <<'DL'
/* Static build for the PS5 (Ghost Play): libaacs is linked into the title. */
#include "dl.h"
#include <string.h>
#define AACS(name) extern void name(void);
#define AACS_FUNCS(X) X(aacs_init) X(aacs_open) X(aacs_open2) X(aacs_open_device) X(aacs_close) \
  X(aacs_decrypt_unit) X(aacs_decrypt_bus) X(aacs_select_title) X(aacs_set_fopen) X(aacs_register_file) \
  X(aacs_get_vid) X(aacs_get_pmsn) X(aacs_get_mk) X(aacs_get_disc_id) X(aacs_get_mkb_version) \
  X(aacs_get_bus_encryption) X(aacs_get_content_cert_id) X(aacs_get_bdj_root_cert_hash) \
  X(aacs_get_device_binding_id) X(aacs_get_device_nonce)
AACS_FUNCS(AACS)
static const struct { const char *name; void (*fn)(void); } k_aacs[] = {
#define ENTRY(name) {#name, name},
  AACS_FUNCS(ENTRY)
};
static int k_handle;
void *dl_dlopen(const char *path, const char *version)
{
  (void)version;
  return path && !strcmp(path, "libaacs") ? (void *)&k_handle : NULL;
}
void *dl_dlsym(void *handle, const char *symbol)
{
  if (handle != &k_handle || !symbol) return NULL;
  for (unsigned i = 0; i < sizeof k_aacs / sizeof k_aacs[0]; i++)
    if (!strcmp(k_aacs[i].name, symbol)) return (void *)k_aacs[i].fn;
  return NULL;
}
int dl_dlclose(void *handle) { (void)handle; return 0; }
const char *dl_get_path(void) { return NULL; }
DL
      configure "${dir}" --disable-bdjava-jar --without-fontconfig --without-freetype --without-libxml2 \
        --disable-examples
      sed -i '' 's/^Libs.private:.*/Libs.private: -laacs -lgcrypt -lgpg-error/' "${OUT}/lib/pkgconfig/libbluray.pc" ;;
    libgpg-error)
      # Cross builds need the target's lock object: the PS5's pthread_mutex_t is a pointer, NULL when
      # initialised (FreeBSD's libthr), so the lock is eight zero bytes.
      cat >"${dir}/src/syscfg/lock-obj-pub.freebsd.h" <<'LOCK'
typedef struct
{
    long _vers;
    union {
        volatile char _priv[8];
        long _x_align;
        long *_xp_align;
    } u;
} gpgrt_lock_t;

#define GPGRT_LOCK_INITIALIZER {1,{{0,0,0,0,0,0,0,0}}}
LOCK
      # The SDK's unistd.h does not declare environ.
      sed -i '' 's/^#include "gpgrt-int.h"/#include "gpgrt-int.h"\nextern char **environ;/' "${dir}/src/spawn-posix.c"
      configure "${dir}" --disable-nls --disable-languages --disable-tests --enable-install-gpg-error-config ;;
    libgcrypt)  configure "${dir}" --disable-asm --disable-padlock-support --disable-jent-support --disable-tests \
                  --with-libgpg-error-prefix="${OUT}" ;;
    libaacs)    # The KEYDB.cfg parser needs a Bison newer than macOS's 2.3.
                YACC="/opt/homebrew/opt/bison/bin/bison -y" configure "${dir}" --with-libgcrypt-prefix="${OUT}" \
                  --with-gpg-error-prefix="${OUT}"
                # Linked statically beside libbluray, whose private helpers (str_dup, file_open, ...) share
                # names with libaacs's: everything libaacs defines outside its aacs_ API gets a prefix.
                "${P}nm" -g --defined-only "${OUT}/lib/libaacs.a" 2>/dev/null | awk 'NF==3 {print $3}' \
                  | grep -v '^aacs_' | sort -u | awk '{print $1, "laacs_" $1}' >"${dir}.redefine"
                llvm-objcopy --redefine-syms="${dir}.redefine" "${OUT}/lib/libaacs.a" ;;
  esac
  echo "    ok"
done
rm -rf "${OUT}/share" "${OUT}/lib/"*.la   # bin/ keeps libgcrypt-config for later libaacs runs

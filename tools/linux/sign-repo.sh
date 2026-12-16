#!/bin/bash
# Signs a CI build's Linux packages and makes the apt and dnf repositories
# that tools/linux/ci-publish.sh publishes (#481):
#
#   tools/linux/sign-repo.sh DIR
#
# In DIR (the .deb and .rpm packages and the debug tarballs of ci-build.sh):
#   - every .rpm gets an RPM signature (rpmsign, the repository key);
#   - an apt "flat" repository: Packages, Packages.xz, Release, InRelease and
#     Release.gpg (both signed with the repository key);
#   - DIR/repodata: the dnf repository's metadata (createrepo_c), with
#     repomd.xml.asc, its signature; the packages are named
#     latest-linux/NAME.rpm in it, relative to the base URL
#     https://github.com/airos-works/summit/releases/download/, so the
#     metadata is published as the release "repodata" and the packages stay
#     in "latest-linux";
#   - SHA256SUMS over every file published, and SHA256SUMS.minisig, signed
#     with Summit's release key (#410).
#
# The keys come from the key store SUMMIT_SIGNING_DIR (CI: the Summit build
# server's /data2/signing, read by the runner's user only; its README says
# what each file is): summit-linux-repo.secret.asc (OpenPGP, no passphrase)
# and summit-release.key (minisign, no password). The secret key goes into a
# GnuPG home of this run only, gone when the script ends.
#
# Needs gpg, rpmsign (rpm), createrepo_c, apt-ftparchive (apt-utils), xz and
# minisign: the build server has them (airos-ci server/setup-summit-server.sh).
set -euo pipefail
DIR="$(realpath "${1:?usage: tools/linux/sign-repo.sh DIR}")"
KEYS="${SUMMIT_SIGNING_DIR:-/data2/signing}"
RELEASE_TAG="${SUMMIT_LINUX_RELEASE:-latest-linux}"
for tool in gpg rpmsign createrepo_c apt-ftparchive xz minisign; do
    command -v "$tool" >/dev/null || { echo "sign-repo: $tool is not installed" >&2; exit 1; }
done
for key in summit-linux-repo.secret.asc summit-release.key; do
    [ -r "$KEYS/$key" ] || { echo "sign-repo: no $KEYS/$key" >&2; exit 1; }
done
shopt -s nullglob
debs=("$DIR"/*.deb) rpms=("$DIR"/*.rpm)
[ ${#debs[@]} -gt 0 ] || [ ${#rpms[@]} -gt 0 ] || { echo "sign-repo: no packages in $DIR" >&2; exit 1; }

# A GnuPG home of this run (short path: gpg-agent's socket lives in it when
# the runner's user has no /run/user directory).
GNUPGHOME="$(mktemp -d /tmp/summit-gpg.XXXXXX)"
export GNUPGHOME
cleanup() { gpgconf --kill gpg-agent 2>/dev/null || true; rm -rf "$GNUPGHOME"; }
trap cleanup EXIT
gpg --batch --quiet --import "$KEYS/summit-linux-repo.secret.asc" 2>/dev/null
FPR="$(gpg --batch --with-colons --list-secret-keys | awk -F: '/^fpr/ { print $10; exit }')"
[ -n "$FPR" ] || { echo "sign-repo: no secret key in $KEYS/summit-linux-repo.secret.asc" >&2; exit 1; }
echo "sign-repo: repository key $FPR"

# The packages' own signatures (dnf checks them: gpgcheck=1).
if [ ${#rpms[@]} -gt 0 ]; then
    # (rpm warns that GPG_TTY cannot be set: there is no terminal, and no
    # passphrase to ask for.)
    rpmsign --addsign --define "_gpg_name $FPR" --define "_gpg_path $GNUPGHOME" \
        --define "_openpgp_sign gpg" "${rpms[@]}" > /dev/null 2> >(grep -v GPG_TTY >&2)
    for rpm in "${rpms[@]}"; do
        rpm -qp --qf '%{SIGPGP:pgpsig}%{RSAHEADER:pgpsig}\n' "$rpm" 2>/dev/null | grep -qi "${FPR: -16}" \
            || { echo "sign-repo: $(basename "$rpm") is not signed" >&2; exit 1; }
    done
    echo "sign-repo: ${#rpms[@]} .rpm signed"
fi

# apt: a flat repository in DIR ("deb URL ./"; Filename relative to DIR).
if [ ${#debs[@]} -gt 0 ]; then
    (cd "$DIR" && apt-ftparchive packages . > Packages)
    xz -9 -k -f "$DIR/Packages"
    (cd "$DIR" && apt-ftparchive \
        -o APT::FTPArchive::Release::Origin=Summit \
        -o APT::FTPArchive::Release::Label="Summit Browser" \
        -o APT::FTPArchive::Release::Suite=stable \
        -o APT::FTPArchive::Release::Codename=summit \
        -o APT::FTPArchive::Release::Architectures="amd64 arm64" \
        -o APT::FTPArchive::Release::Description="Summit Browser packages (https://summitbrowser.works)" \
        release . > Release.new)
    mv "$DIR/Release.new" "$DIR/Release"
    gpg --batch --yes --local-user "$FPR" --digest-algo SHA512 --clearsign -o "$DIR/InRelease" "$DIR/Release"
    gpg --batch --yes --local-user "$FPR" --digest-algo SHA512 --armor --detach-sign -o "$DIR/Release.gpg" "$DIR/Release"
    echo "sign-repo: apt repository (${#debs[@]} .deb)"
fi

# dnf: DIR/repodata, the packages under the release's name.
if [ ${#rpms[@]} -gt 0 ]; then
    rm -rf "$DIR/repodata"
    createrepo_c --quiet --no-database --general-compress-type=gz \
        --location-prefix "$RELEASE_TAG/" --outputdir "$DIR" "$DIR" >/dev/null
    # createrepo_c writes into DIR/repodata; nothing else of DIR changes.
    gpg --batch --yes --local-user "$FPR" --digest-algo SHA512 --armor --detach-sign \
        -o "$DIR/repodata/repomd.xml.asc" "$DIR/repodata/repomd.xml"
    echo "sign-repo: dnf repository metadata ($(ls "$DIR/repodata" | wc -l) files)"
fi

# The public key, for people who add the repository by hand.
gpg --batch --armor --export "$FPR" > "$DIR/summit-browser.asc"
gpg --batch --export "$FPR" > "$DIR/summit-browser.gpg"

# SHA256SUMS of what latest-linux carries, signed with the release key.
# (the files ci-publish.sh uploads).
(cd "$DIR" && find . -maxdepth 1 -type f \( -name '*.deb' -o -name '*.rpm' -o -name '*.AppImage' -o -name '*.zsync' -o -name '*.tar.xz' -o -name 'Packages*' \
    -o -name 'Release*' -o -name InRelease -o -name 'summit-browser.*' \) -printf '%f\n' | LC_ALL=C sort \
    | xargs -d '\n' sha256sum) > "$DIR/SHA256SUMS"
commit="${GITHUB_SHA:-$(git -C "$(dirname "$0")" rev-parse HEAD 2>/dev/null || echo unknown)}"
minisign -S -s "$KEYS/summit-release.key" -m "$DIR/SHA256SUMS" \
    -t "summit release $RELEASE_TAG ${commit:0:10} $(date -u +%Y-%m-%dT%H:%MZ)" >/dev/null
echo "sign-repo: SHA256SUMS signed ($(wc -l < "$DIR/SHA256SUMS") files)"

#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(awk '/^Version:/ {print $2; exit}' "$REPO_DIR/packaging/maleoon910-wayland-compat.spec")"

if ! command -v rpmbuild >/dev/null 2>&1; then
    echo "错误: 未安装 rpmbuild，请先执行: sudo dnf install rpm-build gcc make" >&2
    exit 1
fi

if [ ! -f "$REPO_DIR/blobs/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0" ]; then
    echo "错误: 尚未提取闭源驱动到 ./blobs/，请先执行:" >&2
    echo "  ./scripts/extract-blobs.sh --from <原厂麒麟或UOS根目录>" >&2
    exit 1
fi

WORK="$(mktemp -d /tmp/maleoon910-rpmbuild.XXXXXX)"
trap "rm -rf \"$WORK\"" EXIT

mkdir -p "$WORK"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
STAGE="$WORK/maleoon910-wayland-compat-$VERSION"
mkdir -p "$STAGE"
cp -a "$REPO_DIR"/{LICENSE,README.md,Makefile,src,config,scripts,blobs} "$STAGE/"
tar -C "$WORK" -czf "$WORK/SOURCES/maleoon910-wayland-compat-$VERSION-local.tar.gz" "maleoon910-wayland-compat-$VERSION"
cp "$REPO_DIR/packaging/maleoon910-wayland-compat.spec" "$WORK/SPECS/"

rpmbuild --define "_topdir $WORK" -bb "$WORK/SPECS/maleoon910-wayland-compat.spec"

mkdir -p "$REPO_DIR/dist"
cp -a "$WORK"/RPMS/aarch64/maleoon910-wayland-compat-*.rpm "$REPO_DIR/dist/"
echo ""
echo "本地个人 RPM 构建完成："
ls -lh "$REPO_DIR"/dist/maleoon910-wayland-compat-*.rpm
echo "安装命令: sudo dnf install --nogpgcheck $REPO_DIR/dist/maleoon910-wayland-compat-*.rpm"
echo "注意: 该 RPM 包含你本机提取的专有驱动，请仅用于个人设备，勿公开分发。"

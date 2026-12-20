#!/bin/sh
# 為目前的使用者安裝 JEditor Native，不需要 root：程式放到 ~/.local/opt/jeditor-native，
# 應用程式選單的項目與圖示放到 XDG 資料夾，~/.local/bin/jeditor-native 是指向執行檔的連結。
# 再執行一次即可更新；uninstall.sh 會移除這些檔案。
# Install JEditor Native for the current user without root: the program goes to ~/.local/opt/jeditor-native,
# the application-menu entry and the icon to the XDG folders, and ~/.local/bin/jeditor-native links to the
# executable. Run it again to update; uninstall.sh removes these files.
set -eu

name=jeditor-native
program=JEditorNative
source_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
target_dir="$HOME/.local/opt/$name"
bin_dir="$HOME/.local/bin"
apps_dir="$data_home/applications"
icons_dir="$data_home/icons/hicolor"
executable="$target_dir/$program"

if [ ! -x "$source_dir/$program" ] || [ ! -f "$source_dir/$name.desktop" ]; then
    echo "install.sh: run it from the extracted JEditor Native folder ($program not found)" >&2
    exit 1
fi

# 先複製到暫存資料夾再換上，複製失敗時舊版本仍可用；-P 保留 Qt 函式庫的符號連結
# Copy into a staging folder and swap it in, so a failed copy leaves the old version usable; -P keeps the
# symbolic links between Qt's libraries.
installed=$(CDPATH='' cd -- "$target_dir" 2>/dev/null && pwd -P || true)
if [ "$source_dir" != "$installed" ]; then
    mkdir -p -- "$(dirname -- "$target_dir")"
    rm -rf -- "$target_dir.new"
    cp -RP -- "$source_dir" "$target_dir.new"
    rm -rf -- "$target_dir"
    mv -- "$target_dir.new" "$target_dir"
fi

# 桌面項目的 Exec 是加引號的參數：反斜線、雙引號、反引號、$ 要跳脫，% 要寫成 %%
# The desktop entry's Exec takes quoted arguments: backslash, double quote, backtick and $ are escaped and % is
# doubled.
desktop_quote() {
    printf '%s' "$1" | sed -e 's/\\/\\\\\\\\/g' -e 's/"/\\"/g' -e 's/`/\\`/g' -e 's/\$/\\$/g' -e 's/%/%%/g'
}

exec_value=$(desktop_quote "$executable")
mkdir -p -- "$apps_dir"
desktop="$apps_dir/$name.desktop"
while IFS= read -r line || [ -n "$line" ]; do
    case $line in
        Exec=*) printf 'Exec="%s" %%f\n' "$exec_value" ;;
        *) printf '%s\n' "$line" ;;
    esac
done < "$target_dir/$name.desktop" > "$desktop.tmp"
mv -- "$desktop.tmp" "$desktop"

mkdir -p -- "$icons_dir/256x256/apps"
cp -- "$target_dir/$name.png" "$icons_dir/256x256/apps/$name.png"

mkdir -p -- "$bin_dir"
rm -f -- "$bin_dir/$name"
ln -s -- "$executable" "$bin_dir/$name"

# 選單與圖示的快取工具不一定有裝，沒有時桌面環境會自己重新掃描
# The menu and icon cache tools may be missing; the desktop environment rescans on its own then.
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q "$apps_dir" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f "$icons_dir" || true
fi

echo "JEditor Native is installed in $target_dir"
case ":${PATH:-}:" in
    *":$bin_dir:"*) ;;
    *) echo "Add $bin_dir to PATH to start it with: $name" ;;
esac

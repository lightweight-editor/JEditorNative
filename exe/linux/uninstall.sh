#!/bin/sh
# 移除 install.sh 為目前的使用者安裝的 JEditor Native；使用者的設定保留不動
# Remove the JEditor Native that install.sh installed for the current user; the user's settings are kept.
set -eu

name=jeditor-native
data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
target_dir="$HOME/.local/opt/$name"
bin_dir="$HOME/.local/bin"
apps_dir="$data_home/applications"
icons_dir="$data_home/icons/hicolor"

# 只刪符號連結，不動使用者自己放在同名位置的檔案 / Only a symbolic link is removed, never a user's own file.
if [ -L "$bin_dir/$name" ]; then
    rm -f -- "$bin_dir/$name"
fi
rm -f -- "$apps_dir/$name.desktop" "$icons_dir/256x256/apps/$name.png"
rm -rf -- "$target_dir" "$target_dir.new"

if command -v update-desktop-database >/dev/null 2>&1 && [ -d "$apps_dir" ]; then
    update-desktop-database -q "$apps_dir" || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1 && [ -d "$icons_dir" ]; then
    gtk-update-icon-cache -q -t -f "$icons_dir" || true
fi

echo "JEditor Native was removed; your settings are kept"

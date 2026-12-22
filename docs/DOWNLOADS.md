# Download and install packages

## Download on PS3

The **Homebrew** tab lists apps from [their developers’ releases](https://github.com/HunterBowTen/ps3-homebrew-catalog). You can also [add your own lists](CONFIG.md).

1. Select a title and press **START** to queue it.
2. Open **Downloads**. Press **✕** to pause or resume a download, or **L2 / R2** to change its place in the queue.
3. When the download finishes, press **✕** to send it to the XMB.
4. On the XMB, go to **Game → ★ Package Manager → ★ PlayStation™Network Content** and select the package to install it.

To download while PKG Manager is closed, choose **Download in background** on the title page. Restart the PS3 to start the download in the [PS3 Download Manager](DEVELOPMENT.md#background-downloads).

## Download on a computer

Download the Windows, macOS or Linux archive from the [latest release](https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest). Unpack it and open PKG Manager. See the included `README.txt` for instructions for your system.

Download a package and copy it to a USB drive. If your list includes licence files, copy the `exdata` folder beside the downloads to the root of the drive as well.

## Install from USB

Connect a FAT32, exFAT or NTFS drive to the PS3. PKG Manager reads all three without a plugin.

Open **Downloads**, select the package on the drive and press **✕**. PKG Manager unpacks it directly onto the PS3 without copying the package first. It looks for the licence in your list or the drive’s `exdata` folder.

## Troubleshooting

- **Missing a title?** Press **△** and check **Regions**. The catalog shows your region by default.
- **Out of space?** Free up space and choose **Retry**. PKG Manager keeps the partial download.
- **Crash or freeze?** [Open an issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues/new/choose) with a photo and the steps that led to it. Logs are in `/dev_hdd0/game/PKG228000/USRDIR/data/`. Attach `pkg-manager.log` or, after restarting, `pkg-manager.prev.log`. Remove private URLs and credentials first.

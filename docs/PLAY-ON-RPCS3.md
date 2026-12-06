# Download, install and play a game in RPCS3

PKG Manager runs in RPCS3, the PS3 emulator, from the same `.pkg` as on the console. This guide takes
one title from your list to playing it in RPCS3. It was tested with RPCS3 0.0.44 for macOS (Apple
silicon); the steps are the same on Windows and Linux.

## What you need

- RPCS3 with the PS3 system software installed (**File > Install Firmware**).
- PKG Manager installed in RPCS3: **File > Install Packages/Raps/Edats**, then pick the PKG Manager
  `.pkg`. It appears in RPCS3's game list.
- A content list added in PKG Manager (see [Add your lists](../README.md#add-your-lists)).

RPCS3's keyboard pad, as it comes:

| Pad | Key |
| --- | --- |
| Cross / Circle / Square / Triangle | X / C / Z / V |
| Start / Select | Return / Space |
| PS button | Backspace |
| L1 / R1 | Q / E |
| D-pad | Arrow keys |

Keys reach the game only while RPCS3's game window is in front. Change them in **Pads**.

## 1. Download the title in PKG Manager

1. Start PKG Manager from RPCS3's game list (select it and press Return, or double-click it).
2. Find the title and press **Start** to add it to the download queue (or open it and choose
   **Download**).
3. Watch it on the **Downloads** tab until it is finished.

## 2. Send it to the XMB

1. On the **Downloads** tab, select the finished download and press **Cross** (**Send to XMB**).
   PKG Manager shows **How to install "title"** with the steps for RPCS3 (it can tell it runs in
   the emulator); press **Cross** on **OK**. Nothing is installed yet: the package now waits for the
   PS3's own installer. It moves to the end of the **Downloads** list as **Waiting in XMB - in
   RPCS3: File > Boot VSH/XMB, then Game > ★ Install**, and the title's page says **Install from
   the XMB**.
2. Quit PKG Manager: press **Circle** and confirm, or **PS button > Exit Game**.

## 3. Install it from the XMB

RPCS3 does not install waiting packages by itself, and nothing in RPCS3 tells you one is waiting. You
install it from the emulated XMB, as on a console. On a console the entries are under **Game >
Package Manager > PlayStation Network Content**; RPCS3's XMB lists them directly in the **Game**
column.

1. In RPCS3, choose **File > Boot VSH/XMB**.
   - The first time takes several minutes (RPCS3 prepares the system software once). The XMB then
     offers to rebuild its database (press **Cross**) and runs its first setup: language, screen,
     time zone, date and time. Skip the internet setup with **Circle**.
   - Later it starts in under half a minute.
2. Press the **PS button** (Backspace) once; the XMB does not react to the pad before that.
3. In the **Game** column, go **Up** to the **★ Install** entries and select the one with your
   title (other packages you sent earlier are listed there too), then press **Cross**. Wait for
   **Install completed**, then press **Circle**.
4. Leave the XMB with **Emulation > Stop**. In full screen the menu bar is hidden: move the pointer
   to the top of the screen to show it. Do not start the game from the XMB: in RPCS3 that can end in
   a black screen, and you then have to restart RPCS3.

Other packages you sent to the XMB stay in the **★ Install** list until you install them or delete
them there (**Triangle > Delete**).

## 4. Play it

1. Press **Refresh** in RPCS3's toolbar. The title appears in the game list as an **HDD Game**.
2. Select it and press Return, or double-click it. The first start of a new game takes longer while
   RPCS3 prepares it. Many games then copy their data to the hard disk once ("Game data will be
   installed to your hard disk drive"): press **Cross** for **OK**.
3. To stop playing, use **Emulation > Stop** or quit from the game's own menu.

## When something goes wrong

- **The title is not in the list:** press **Refresh**. If it is still missing, it was not installed:
  boot the XMB again and check the **★ Install** list.
- **RPCS3 says the application has likely crashed on the first start:** stop it
  (**Emulation > Stop**) and start the game again. A second start often works once RPCS3 has
  prepared the game.
- **The game stops right after it starts:** some packages hold only part of a game (for example a
  trial launcher whose data comes separately). Check RPCS3's log window (or its
  `RPCS3.log` file) for a missing file, and try another package.
- **Paid content does not start:** it needs its licence. See [Licences](DEVELOPMENT.md#licences).
- **The XMB ignores the keys:** click RPCS3's game window, then press the **PS button** once.

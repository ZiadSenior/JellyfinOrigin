# Install Prism on an LG TV

You can install Prism — a native Jellyfin client for LG webOS — via **Homebrew Channel / Glasshouse** or manually with the `.ipk` file.

## With Homebrew Channel / Glasshouse (Recommended)

1. Open **Homebrew Channel** or **Glasshouse** on your LG webOS TV.
2. Open **Settings → Repositories** and add:
   ```text
   https://raw.githubusercontent.com/ZiadSenior/Prism/main/apps.json
   ```
3. Find **Prism** in the catalog and install it.
4. Open **Prism** and connect to your Jellyfin server using **Quick Connect** or your Jellyfin username and password.

## With a Computer (Developer Mode / webOS Dev Manager)

**You need:** a computer on the same network as the TV, and `tv.prism.app_<version>_arm.ipk` from the [Releases](https://github.com/ZiadSenior/Prism/releases) page.

1. On the TV, open the LG Content Store, search for **Developer Mode**, and install it.
2. Open **Developer Mode**, sign in with a free LG developer account, turn **Dev Mode Status** on (the TV restarts), then turn **Key Server** on.
3. On the computer, open [webOS Dev Manager](https://github.com/webosbrew/dev-manager-desktop/releases), add your TV's IP address and passphrase, and install the `.ipk`.
4. Open **Prism** and sign in to your Jellyfin server.

# Source code and license (must accompany any release)

This port runs on **OpenBF1942-Plus**, licensed under the **GNU Affero General Public
License, version 3.0 (AGPL-3.0)**. The full license text is in [`LICENSE`](LICENSE).

Because the port is a modified version of AGPL-licensed software, **whoever distributes
the built app (the VPK), or runs it as a network service, must offer the complete
corresponding source** of this modified version to every recipient, under the same AGPL-3.0.

This file is the **written offer** required by the license. It must travel with every copy
of the release (in the download, the release page, or an accompanying text file).

---

## Written offer

> The binary you received is a modified version of OpenBF1942-Plus, licensed under the GNU
> Affero General Public License v3.0. The complete corresponding source code for this exact
> build is available at:
>
> **https://github.com/edhogan1224/bf1942-vita**
>
> The commit a release was built from is named in the file SOURCE-COMMIT.txt that comes with it.
>
> If that address is unavailable, the maintainer will provide the corresponding source on
> request for a period of at least three years, at no more than the cost of distribution.

> For every release, make sure that address holds the source of the exact build being shipped
> (the commit in SOURCE-COMMIT.txt). An offer with no working source location does not satisfy
> the AGPL.

---

## What "corresponding source" means here

- The engine source under `upstream/` and the Vita port source under `vita/`, at the exact
  revision the shipped VPK was built from.
- The build scripts needed to reproduce the VPK (`tools/build-vita.sh`, `vita/CMakeLists.txt`
  and what they invoke).
- It does **not** include Battlefield 1942's own game data. The release ships **no game
  files**; each player supplies their own legally-owned copy (see the in-app setup check and
  the player README). The game data is not part of this project and is not AGPL-licensed.

## Third-party components

The build also links the VitaSDK, vitaGL, vitashark, and Jolt Physics, each under its own
license. Their licenses and notices are in `release/licenses/` and travel with every release, in
the folder beside the package and inside the package itself (`licenses/`).

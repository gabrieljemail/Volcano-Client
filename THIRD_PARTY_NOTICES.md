# Third-party notices

## Horizon
Some files are ported to C++ from [Horizon](https://github.com/horizon-rust/horizon), copyright the Horizon Team and
its contributors, under the GNU Lesser General Public License, version 3 or later
([LGPL-3.0](LICENSES/LGPL-3.0.txt), which adds permissions to [GPL-3.0](LICENSES/GPL-3.0.txt)).

Each of these files says so in its first two lines and names the Rust source it comes from. To list them:

```
rg -l "SPDX-License-Identifier: LGPL-3.0-or-later" src tests
```

They were changed in being ported: rewritten in C++, adapted to Volcano's protocol version and renderer, December 2026.

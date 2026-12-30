# Third-party notices

The native game build uses SDL2 (zlib license), optional YMFM synthesis (BSD
3-Clause), and optional stb image decoding (MIT/public-domain dual license).
The shipped shaders have their own notice in `shaders/LICENSE`.
Dependency implementations are fetched at the revisions and SHA256 hashes in
`dependencies.json`; they are not included in the repository's source package.

Desktop binary packages include the applicable notices in `licenses/`.
GCC-built packages also include the GCC library licenses and runtime exception.
These licenses do not grant rights to Nintendo/game ROM data or user-supplied
patches. Neither ROM contents nor extracted game assets are bundled.

The Vita port uses VitaSDK's newlib runtime, system import stubs and GCC
libraries. VitaSDK tool sources and component licenses are available at
https://github.com/vitasdk. The Vita package includes the GCC runtime notices
and the license for the statically linked SDL2 implementation. VitaSDK itself
is downloaded as a build tool, rather than included in this repository.


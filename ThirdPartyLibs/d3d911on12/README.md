# D3D11-on-12 headers

This directory contains a Microsoft-authored Direct3D header used by the
Windows build:

- `include/d3d11on12.h` declares the Direct3D 11-on-12 COM interfaces. It is
  a Microsoft-generated header (the file identifies MIDL compiler version
  8.01.0628 and carries Microsoft's copyright notice).
- `LICENSE.txt` contains the MIT license notice distributed with this copy.

## Why this file is here

The project builds ReShade's D3D11-on-12 integration. In particular,
`ThirdPartyLibs/ReShade/source/d3d11/d3d11on12_device.hpp` implements
`ID3D11On12Device2` and includes `d3d11on12.h`. The header is therefore a
compile-time dependency of the D3D11-on-12 hooking layer.

The header is kept in the repository so the project has a known declaration
set for this dependency instead of relying on the exact contents of whichever
Windows SDK is installed on a build machine. The project still uses the
installed Windows SDK for the rest of the Windows platform headers and
libraries.

This is a header file, not an implementation of D3D11-on-12 and not a
redistributable runtime. Availability of the corresponding interfaces at
runtime is determined by the Windows version and graphics stack.

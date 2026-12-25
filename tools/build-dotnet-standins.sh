#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Compiles rt/dotnet/standin/<name>.cs into bases/dotnet/1/files/dotnet/standin/<name>.dll (docs/dotnet.md#steam), which
# are in the repository: a build of an app needs no C# compiler. The same source gives the same bytes with the same SDK.
#   tools/build-dotnet-standins.sh          Environment: DOTNET (the .NET 8 SDK's `dotnet`, default the one on PATH)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); dotnet=${DOTNET:-dotnet}; tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
for f in "$root"/rt/dotnet/standin/*.cs; do
  n=$(basename "$f" .cs); mkdir -p "$tmp/$n"
  cat > "$tmp/$n/$n.csproj" <<P
<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><TargetFramework>net8.0</TargetFramework><AssemblyName>$n</AssemblyName><Optimize>true</Optimize>
<Deterministic>true</Deterministic><DebugType>none</DebugType><GenerateAssemblyInfo>false</GenerateAssemblyInfo><GenerateTargetFrameworkAttribute>false</GenerateTargetFrameworkAttribute>
<PathMap>$tmp=/standin,$root=/pisco</PathMap><EnableDefaultCompileItems>false</EnableDefaultCompileItems></PropertyGroup><ItemGroup><Compile Include="$f" /></ItemGroup></Project>
P
  "$dotnet" build "$tmp/$n" -c Release -o "$tmp/out" -v q > "$tmp/log" || { cat "$tmp/log"; exit 1; }
  cp "$tmp/out/$n.dll" "$root/bases/dotnet/1/files/dotnet/standin/$n.dll"; echo "$n.dll: $(wc -c < "$tmp/out/$n.dll") bytes"
done

{
  lib,
  llvmPackages,
  pkg-config,
  raylib,
  glfw,
  json_c,
  curl,
  openssl,
  llhttp,
  md4c,
  stb,
  libwebp,
  glib,
  makeWrapper,
  mesa,
  portable ? false,
}:
llvmPackages.stdenv.mkDerivation {
  pname = "office";
  version = "0.1.0";
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../Makefile
      ../../assets
      ../../modules/agent
      ../../modules/office
      ../../src
      ../../vendor/aids.h
      ./main.c
      ./project.mk
    ];
  };

  nativeBuildInputs = [pkg-config] ++ lib.optional portable makeWrapper;
  buildInputs = [raylib glfw json_c curl openssl llhttp md4c stb libwebp glib];
  enableParallelBuilding = true;
  # Link the bundled Mesa vendor libraries so GLVND can find them.
  makeFlags = lib.optional portable "CLANKER_MESA_LIB=${lib.getLib mesa}/lib";
  buildFlags = ["office"];
  installTargets = ["install-office"];
  installFlags = ["PREFIX=$(out)"];
  postInstall = lib.optionalString portable ''
    wrapProgram "$out/bin/office" \
      --set LIBGL_ALWAYS_SOFTWARE 1 \
      --set LIBGL_DRIVERS_PATH ${lib.getLib mesa}/lib/dri \
      --set __GLX_VENDOR_LIBRARY_NAME mesa \
      --set __EGL_VENDOR_LIBRARY_FILENAMES ${lib.getLib mesa}/share/glvnd/egl_vendor.d/50_mesa.json
  '';

  meta = {
    description = "Pixel-art office for Pi, Claude Code, Codex, and AGY agents";
    mainProgram = "office";
    platforms = lib.platforms.linux;
  };
}

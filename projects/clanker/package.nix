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
  mpv-unwrapped,
  makeWrapper,
  mesa,
  portable ? false,
}:
llvmPackages.stdenv.mkDerivation {
  pname = "clanker";
  version = "0.1.0";
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../Makefile
      ../../assets
      ../../modules/agent
      ../../prompts
      ../../skills
      ../../src
      ../../vendor/aids.h
      ./main.c
      ./project.mk
    ];
  };

  nativeBuildInputs = [pkg-config] ++ lib.optional portable makeWrapper;
  buildInputs = [raylib glfw json_c curl openssl llhttp md4c stb libwebp glib mpv-unwrapped];
  enableParallelBuilding = true;
  # The AppImage cannot rely on the host's GL driver matching its bundled libraries.
  # Link the Mesa vendor libraries so GLVND can find them without changing LD_LIBRARY_PATH.
  makeFlags = lib.optional portable "CLANKER_MESA_LIB=${lib.getLib mesa}/lib";
  buildFlags = ["clanker-app"];
  installTargets = ["install-clanker"];
  installFlags = ["PREFIX=$(out)"];
  postInstall = lib.optionalString portable ''
    wrapProgram "$out/bin/clanker" \
      --set LIBGL_ALWAYS_SOFTWARE 1 \
      --set LIBGL_DRIVERS_PATH ${lib.getLib mesa}/lib/dri \
      --set __GLX_VENDOR_LIBRARY_NAME mesa \
      --set __EGL_VENDOR_LIBRARY_FILENAMES ${lib.getLib mesa}/share/glvnd/egl_vendor.d/50_mesa.json
  '';

  meta = {
    description = "Desktop chat for Pi, Claude Code, and AGY agents";
    mainProgram = "clanker";
    platforms = lib.platforms.linux;
  };
}

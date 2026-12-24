{
  description = "Dynamic linking development loader and Clanker chat app";

  inputs = {
    nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";
    flake-parts.url = "github:hercules-ci/flake-parts";
    llm-agents = {
      url = "github:numtide/llm-agents.nix";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs = inputs @ {
    self,
    nixpkgs,
    flake-parts,
    ...
  }:
    flake-parts.lib.mkFlake {inherit inputs;} {
      imports = [
        # To import an internal flake module: ./other.nix
        # To import an external flake module:
        #   1. Add foo to inputs
        #   2. Add foo as a parameter to the outputs function
        #   3. Add here: foo.flakeModule
      ];
      systems = ["x86_64-linux" "aarch64-linux" "aarch64-darwin" "x86_64-darwin"];
      perSystem = {
        pkgs,
        system,
        ...
      }: let
        clankerShell = pkgs.mkShell.override {stdenv = pkgs.llvmPackages.stdenv;};
        clankerTools = [pkgs.pkg-config pkgs.xdotool] ++ pkgs.lib.optional pkgs.stdenv.hostPlatform.isLinux pkgs.util-linux;
        clankerLibraries = [pkgs.raylib pkgs.glfw pkgs.json_c pkgs.curl pkgs.openssl pkgs.llhttp pkgs.md4c pkgs.stb pkgs.libwebp pkgs.glib pkgs.mpv-unwrapped];
        # GitHub runners do not have the NixOS /run/opengl-driver mount.
        headlessGraphics = {
          LD_LIBRARY_PATH = "${pkgs.lib.getLib pkgs.mesa}/lib";
          LIBGL_DRIVERS_PATH = "${pkgs.lib.getLib pkgs.mesa}/lib/dri";
          __GLX_VENDOR_LIBRARY_NAME = "mesa";
        };
      in {
        # Per-system attributes can be defined here. The self' and inputs'
        # module parameters provide easy access to attributes of the same
        # system.
        _module.args.pkgs = import self.inputs.nixpkgs {
          inherit system;
          overlays = [inputs.llm-agents.overlays.shared-nixpkgs];
          config.allowUnfree = true;
          config.cudaSupport.enable = true;
        };

        packages = pkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isLinux rec {
          clanker = pkgs.callPackage ./projects/clanker/package.nix {};
          clanker-portable = clanker.override {portable = true;};
          office = pkgs.callPackage ./projects/office/package.nix {};
          office-portable = office.override {portable = true;};
          default = clanker;
        };

        devShells = {
          default = clankerShell {
            nativeBuildInputs = clankerTools ++ [
              pkgs.llm-agents.codex
              pkgs.llm-agents.claude-code
              pkgs.llm-agents.antigravity-cli
              pkgs.llm-agents.pi
            ] ++ pkgs.lib.optional (pkgs.lib.meta.availableOn pkgs.stdenv.hostPlatform pkgs.github-copilot-cli)
              pkgs.github-copilot-cli;
            buildInputs = clankerLibraries;
          };
        } // pkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isLinux {
          ci = clankerShell (headlessGraphics // {
            nativeBuildInputs = clankerTools ++ [pkgs.python3 pkgs.xorg-server pkgs.imagemagick pkgs.shared-mime-info];
            buildInputs = clankerLibraries;
          });
        } // pkgs.lib.optionalAttrs (system == "x86_64-linux") {
          windows = let
            mingw = pkgs.pkgsCross.mingw-ucrt-x86_64;
          in pkgs.mkShell (headlessGraphics // {
            packages = [mingw.stdenv.cc pkgs.wineWow64Packages.stable pkgs.python3 pkgs.pkg-config pkgs.xorg-server pkgs.xdotool];
            NIX_CFLAGS_COMPILE_x86_64_w64_mingw32 = "-isystem ${mingw.windows.pthreads}/include";
            NIX_LDFLAGS_x86_64_w64_mingw32 = "-L${mingw.windows.pthreads}/lib";
          });
        };
      };
    };
}

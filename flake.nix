{
  description = "pincast — fast static C++23 CGI pastebin compiled with FTLC and SQLite FTS5";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      ftlc = pkgs.stdenvNoCC.mkDerivation rec {
        pname = "ftlc";
        version = "0.4.22";

        src = pkgs.fetchurl {
          url = "https://github.com/rysana-os/ftlc/releases/download/${version}/ftlc-x64-linux";
          hash = "sha256-YljzCzPNvi4UfjNDeB+t76YDxDOaoI2pgHzZi6ebQaI=";
        };

        dontUnpack = true;
        dontConfigure = true;
        dontBuild = true;

        installPhase = ''
          runHook preInstall
          install -Dm755 "$src" "$out/bin/ftlc"
          runHook postInstall
        '';

        # ftlc produces a static binary without ELF section headers
        dontPatchELF = true;
        dontStrip = true;

        meta = {
          description = "Faster Than Light Compiler (C/C++)";
          homepage = "https://rysana.com/ftlc";
          platforms = [ "x86_64-linux" ];
          mainProgram = "ftlc";
        };
      };

      bloop = pkgs.stdenvNoCC.mkDerivation {
        pname = "bloop";
        version = "0.1.2";

        src = ./bloop;
        dontUnpack = true;

        nativeBuildInputs = [ pkgs.makeWrapper ];

        installPhase = ''
          runHook preInstall
          install -Dm755 "$src" "$out/bin/bloop"
          wrapProgram "$out/bin/bloop" \
            --prefix PATH : ${pkgs.lib.makeBinPath [
              pkgs.coreutils
              pkgs.curl
              pkgs.hostname
              pkgs.python3
            ]}
          runHook postInstall
        '';

        meta = {
          description = "CLI helper for pincast tailnet pastebin";
          platforms = [ "x86_64-linux" ];
          mainProgram = "bloop";
        };
      };

      pincast = pkgs.stdenv.mkDerivation {
        pname = "pincast";
        version = "0.1.2";

        src = pkgs.lib.cleanSourceWith {
          src = ./.;
          filter = path: type:
            let
              base = baseNameOf (toString path);
            in
            !(pkgs.lib.hasPrefix "result" base)
            && base != "build"
            && base != ".git";
        };

        nativeBuildInputs = [ ftlc ];

        buildFlags = [
          "FTLC=ftlc"
          "build"
        ];

        doCheck = true;
        checkPhase = ''
          runHook preCheck
          make FTLC=ftlc test
          runHook postCheck
        '';

        installPhase = ''
          runHook preInstall
          install -Dm755 build/pastebin.cgi "$out/bin/pastebin.cgi"
          ln -s ${bloop}/bin/bloop "$out/bin/bloop"
          runHook postInstall
        '';

        # ftlc produces a static binary without ELF section headers
        dontPatchELF = true;
        dontStrip = true;

        meta = {
          description = "Fast static C++23 CGI pastebin with SQLite FTS5";
          platforms = [ "x86_64-linux" ];
          mainProgram = "pastebin.cgi";
        };
      };
    in
    {
      packages.${system} = {
        default = pincast;
        inherit pincast bloop ftlc;
      };

      checks.${system} = {
        inherit pincast;
      };

      devShells.${system}.default = pkgs.mkShell {
        packages = [
          ftlc
          pkgs.curl
          pkgs.gnumake
          pkgs.python3
          pkgs.unzip
        ];
      };
    };
}

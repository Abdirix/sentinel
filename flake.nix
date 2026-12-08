{
  description = "Sentinel FPGA Ethernet packet processor";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";

  outputs = { nixpkgs, ... }:
    let
      system = "x86_64-linux";
      pkgs = import nixpkgs { inherit system; };
      sentinel = pkgs.stdenv.mkDerivation {
        pname = "sentinel";
        version = "0.3.0";
        src = pkgs.lib.fileset.toSource {
          root = ./.;
          fileset = pkgs.lib.fileset.unions [
            ./CMakeLists.txt
            ./LICENSE
            ./README.md
            ./hardware
            ./include
            ./simulation
            ./software
            ./tests
          ];
        };

        nativeBuildInputs = with pkgs; [
          cmake
          ninja
          verilator
          python3
        ];

        cmakeFlags = [ "-DCMAKE_BUILD_TYPE=Release" ];
        doCheck = true;
        checkPhase = ''
          ctest --output-on-failure
        '';

        meta = with pkgs.lib; {
          description = "Simulation host for the Sentinel FPGA Ethernet packet processor";
          homepage = "https://github.com/Abdirix/sentinel";
          license = licenses.mit;
          platforms = [ "x86_64-linux" ];
        };
      };
    in
    {
      packages.${system} = {
        default = sentinel;
        inherit sentinel;
      };

      apps.${system}.host = {
        type = "app";
        program = "${sentinel}/bin/sentinel-host";
        meta.description = "Run the Sentinel Ethernet host tool";
      };

      checks.${system}.default = sentinel;

      devShells.${system}.default = pkgs.mkShell {
        packages = with pkgs; [
          cmake
          ninja
          pkg-config
          gcc
          gdb
          verilator
          iproute2
          util-linux
          # Vivado is intentionally absent: synthesis uses the host's
          # xilinx-fhs command (see README "FPGA synthesis").
        ];

        shellHook = ''
          echo "Sentinel development shell"
          echo "Rootless TAP tools are available through unshare and ip."
          echo "Vitis is optional and is provided by the host's xilinx-fhs command."
        '';
      };
    };
}

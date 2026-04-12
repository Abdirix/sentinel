{
  description = "Sentinel C++, HLS, and Verilator development environment";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";

  outputs = { nixpkgs, ... }:
    let
      system = "x86_64-linux";
      pkgs = import nixpkgs { inherit system; };
    in
    {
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
        ];

        shellHook = ''
          echo "Sentinel development shell"
          echo "Rootless TAP tools are available through unshare and ip."
          echo "Vitis is optional and is provided by the host's xilinx-fhs command."
        '';
      };
    };
}

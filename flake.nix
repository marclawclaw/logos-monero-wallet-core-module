{
  description = "Logos phi_monero_wallet_core_module — in-process Monero wallet engine wrapping monero_c (wallet2 C ABI).";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    # Monero built from source: the wallet2 C ABI, from the same tree as the family's daemon.
    # marclawclaw's fork adds LOGOS_Wallet_exportSignedKeyImages, which exportSignedKeyImages needs,
    # and LOGOS_Wallet_setAllowMismatchedDaemonVersion, which a regtest wallet needs to refresh.
    logos-monero-nix = {
      url = "github:marclawclaw/logos-monero-nix/b363ac02f17ac28743f0befd9623c91aa7185890";
      inputs.logos-nix.follows = "logos-module-builder/logos-nix";
      inputs.nixpkgs.follows = "logos-module-builder/nixpkgs";
    };
    # Follows THIS module-builder: a skewed generated ABI segfaults in provider init.
    monero_node_module = {
      url = "github:logos-co/logos-monero-node-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, logos-monero-nix, ... }:
    let
      lib = logos-module-builder.inputs.nixpkgs.lib;
      targets = [ "aarch64-darwin" "x86_64-darwin" "aarch64-linux" "x86_64-linux" "x86_64-windows" ];
      module = logos-module-builder.lib.mkLogosModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
        externalLibInputs.monero_wallet2_api_c = {
          input = logos-monero-nix;
          packages.default = "monero-c";
        };
      };
    in
    {
      packages = lib.genAttrs targets (system: module.packages.${system} // {
        monero-c = logos-monero-nix.packages.${system}.monero-c;
      });

      # Who may build, send and delete, against the caller documents the host pushes: no wallet,
      # no monero_c, so it builds in seconds.
      checks.x86_64-linux.caller-gate =
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.x86_64-linux;
        in pkgs.runCommandCC "caller-gate-test" { buildInputs = [ pkgs.nlohmann_json ]; } ''
          mkdir -p src tests
          cp ${./src/caller_gate.h} src/caller_gate.h
          cp ${./tests/caller_gate_test.cpp} tests/caller_gate_test.cpp
          g++ -std=c++17 -Wall -Wextra -Werror -I${logos-module-builder.inputs.logos-cpp-sdk}/cpp \
            tests/caller_gate_test.cpp -o caller_gate_test
          ./caller_gate_test | tee $out
        '';
    };
}

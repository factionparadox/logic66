# A recipe that uses as much as it can of the language, for reading.l66 to read. It isn't
# anybody's: each part is here for something that nixpkgs' recipes do.
{
  lib, stdenv, fetchFromGitHub, pkg-config, zlib, libxml2, jdk, helper, runtimeShell,
  withExtra ? true, withNone ? false, /* a comment */ python3,
  extraFlags ? [ ],
}:
let
  inherit (lib) optional optionals optionalString;
  owner = "some-one";
  add = a: b: a + b;
  pick = { which, other ? "usual", ... }@all: "${which}-${other}-${lib.boolToString (all ? third)}";
  numbers = { one = 1; two = numbers.one + 1; inherit owner; "quoted name" = 4; };
  nested.deep.first = "a";
  nested.deep.second = "b";
in
assert withExtra -> true;
stdenv.mkDerivation (finalAttrs: {
  pname = "sample";
  version = "1.20.3";

  src = fetchFromGitHub {
    inherit owner;
    repo = finalAttrs.pname;
    tag = "v${finalAttrs.version}";
    hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s=";
  };

  patches = [ ./first.patch ../shared/second.patch ];

  postPatch = ''
    one ''${kept} $$ '''quoted''' ''\t|
      two ${numbers.owner} "${toString numbers.two}"

    three \
        ${optionalString withExtra "extra ${zlib}/lib"} ${optionalString withNone "never"}
  '';
  preConfigure = "a \"b\" \${c} $d\n" + pick { which = "x"; third = null; } + "\n" + (add nested.deep.first nested.deep.second);

  nativeBuildInputs = [ pkg-config ] ++ optional stdenv.hostPlatform.isLinux helper;
  buildInputs = with lib; [ zlib libxml2 ] ++ optionals (versionOlder "1.9" finalAttrs.version && !stdenv.hostPlatform.isDarwin) [ python3 ];

  cmakeFlags = [
    (lib.cmakeBool "A" true) (lib.cmakeFeature "B" "c d") "-DOUT=${placeholder "out"}/x"
    "-DV=${lib.versions.majorMinor finalAttrs.version}" "-DDEV=${lib.getDev libxml2}/include"
  ];
  mesonFlags = map (n: "-D${n}=1") (lib.filter (n: n != "b") [ "a" "b" "c" ]) ++ [ (lib.mesonEnable "docs" false) ];
  configureFlags = [ (lib.enableFeature false "x") (lib.withFeatureAs true "z" "${zlib.dev}") ] ++ extraFlags;
  makeFlags = [ "SHELL=${runtimeShell}" "N=${lib.concatMapStringsSep "," (x: x + "!") [ "p" "q" ]}" ("R=" + lib.replaceStrings [ "." ] [ "_" ] finalAttrs.version) ];

  installPhase = let where = "$out/bin"; in ''
    runHook preInstall
    install -D sample ${where}/sample
    makeWrapper ${lib.getExe jdk} ${where}/other --set HERE ${./data.txt}
    runHook postInstall
  '';
  postInstall = "echo ${helper.version}";
  sourceRoot = "${finalAttrs.src.name}/part";
  env.NIX_CFLAGS_COMPILE = "-O${toString (if lib.versionAtLeast finalAttrs.version "1.3" then 3 else 2)}";

  meta = { license = lib.licenses.mit; broken = throw "never asked"; platforms = [ (-1) ] == [ ]; };
})

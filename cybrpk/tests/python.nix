# Some of the ways that a program in Python is written about in nixpkgs, each doing something different.
{ lib, python3Packages, python3, python312Packages, fetchPypi, ffmpeg, withExtra ? true }:
let
  env = python3.withPackages (ps: with ps; [ requests ps.pyyaml ]);
in
python3Packages.buildPythonApplication rec {
  pname = "snake";
  version = "2.1";
  pyproject = true;
  src = fetchPypi { inherit pname version; hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s="; };
  build-system = with python3Packages; [ setuptools wheel ];
  nativeBuildInputs = [ python3Packages.pythonRelaxDepsHook env ];
  dependencies = with python3Packages; [ requests ] ++ lib.optionals withExtra [ pygobject3 ] ++ lib.optionals (pythonOlder "3.11") [ tomli ];
  pythonRelaxDeps = true;
  pythonRemoveDeps = [ "typing" ];
  makeWrapperArgs = [ "--prefix" "PATH" ":" (lib.makeBinPath [ ffmpeg ]) ];
  pythonImportsCheck = [ "snake" ];
  postInstall = ''
    echo ${env}/bin/python ${env.interpreter} ${lib.getExe env} ${python3.interpreter} ${python3.sitePackages}
    echo ${python3Packages.makePythonPath [ python3Packages.requests ]} ${python3.pythonVersion} ${toString python3Packages.isPy3k}
  '';
}

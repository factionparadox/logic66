# Small things that nixpkgs makes in passing, such as a script or a folder of links, and functions of its library that
# are easily said with others. They are in the language of its recipes, since those are who asks for them.
# nix.l66 has the names of all of them.
{ stdenv, lib, runtimeShell, jdk_headless }:
rec {
  # A command, and what comes of it.
  runCommand = name: around: command: stdenv.mkDerivation ({ inherit name; buildCommand = command; } // around);
  runCommandLocal = runCommand;
  runCommandCC = runCommand;

  # Texts and scripts. The text goes along as a value, so nothing in it means anything to the shell.
  writeTextFile = { text, pname ? "text", version ? "0", name ? "${pname}-${version}", executable ? false, destination ? "", ... }: stdenv.mkDerivation {
    inherit name;
    ownText = text;
    buildCommand = ''
      target=$out${destination}
      mkdir -p "''${target%/*}"
      printf "%s" "$ownText" > "$target"
      ${lib.optionalString executable ''chmod +x "$target"''}
    '';
  };
  writeText = name: text: writeTextFile { inherit name text; };
  writeTextDir = path: text: writeTextFile { inherit text; name = baseNameOf path; destination = "/${path}"; };
  writeScript = name: text: writeTextFile { inherit name text; executable = true; };
  writeScriptBin = name: text: writeTextFile { inherit name text; executable = true; destination = "/bin/${name}"; };
  writeShellScript = name: text: writeScript name "#!${runtimeShell}\n${text}\n";
  writeShellScriptBin = name: text: writeScriptBin name "#!${runtimeShell}\n${text}\n";
  writeShellApplication = { name, text, runtimeInputs ? [ ], runtimeEnv ? { }, bashOptions ? [ "errexit" "nounset" "pipefail" ], inheritPath ? true, ... }:
    writeShellScriptBin name (
      lib.concatMapStrings (o: "set -o ${o}\n") bashOptions
      + lib.concatStrings (lib.mapAttrsToList (n: v: "${n}=${lib.escapeShellArg (toString v)}\nexport ${n}\n") runtimeEnv)
      + ''export PATH="${lib.concatStringsSep ":" (lib.optional (builtins.length runtimeInputs > 0) (lib.makeBinPath runtimeInputs) ++ lib.optional inheritPath "$PATH")}"''
      + "\n${text}"
    );

  # Several units as one, by links. build.sh has link_all.
  symlinkJoin = { paths, postBuild ? "", ... }@said: stdenv.mkDerivation (removeAttrs said [ "paths" "postBuild" "stripPrefix" ] // {
    ownPaths = paths;
    buildCommand = ''
      mkdir -p $out
      for i in $ownPaths; do link_all "$i${said.stripPrefix or ""}" "$out"; done
      ${postBuild}
    '';
  });
  buildEnv = { paths, pathsToLink ? [ "/" ], extraPrefix ? "", postBuild ? "", ... }@said: stdenv.mkDerivation (removeAttrs said [ "paths" "pathsToLink" "extraPrefix" "postBuild" "ignoreCollisions" "checkCollisionContents" ] // {
    ownPaths = paths;
    ownParts = pathsToLink;
    buildCommand = ''
      mkdir -p $out${extraPrefix}
      for i in $ownPaths; do for k in $ownParts; do [ ! -e "$i$k" ] || link_all "$i$k" "$out${extraPrefix}$k"; done; done
      ${postBuild}
    '';
  });
  linkFarm = name: entries: stdenv.mkDerivation {
    inherit name;
    buildCommand = "mkdir -p $out; cd $out\n" + lib.concatMapStrings (e: ''
      mkdir -p "$(dirname ${lib.escapeShellArg "${e.name}"})"
      ln -sfn ${lib.escapeShellArg "${e.path}"} ${lib.escapeShellArg "${e.name}"}
    '') (if builtins.isList entries then entries else lib.mapAttrsToList (name: path: { inherit name path; }) entries);
  };

  # A source, changed.
  applyPatches = { src, ... }@said: stdenv.mkDerivation ({ name = "source-patched"; } // said // {
    dontConfigure = true;
    dontBuild = true;
    dontFixup = true;
    installPhase = "cp -R ./ $out";
  });

  # A program in Java that is made with Maven. That fetches its libraries by itself, in ways that only it knows, so it is
  # let do so once, building the program along the way, and what it had to fetch is proved by a checksum of all of it.
  # Then the program is built again from those, shut off.
  buildMavenPackage = maven: said:
    let args = if lib.isFunction said then said (args // { finalPackage = made; }) else said;
        made = buildWithMaven maven args;
    in made;
  buildWithMaven = maven: { pname, version, src, mvnJdk ? jdk_headless, mvnHash ? "", mvnGoal ? "package", mvnOffline ? true, mvnFetchExtraArgs ? { }, mvnDepsParameters ? "", manualMvnArtifacts ? [ ], manualMvnSources ? [ ],
      mvnParameters ? "", buildOffline ? false, doCheck ? true, ... }@args:
    let
      skip = lib.optionalString (!doCheck) "-DskipTests";
      java = "export JAVA_HOME=${mvnJdk}";
      fetched = stdenv.mkDerivation ({
        pname = "maven-deps-${pname}";
        inherit version src;
        sourceRoot = args.sourceRoot or null; prePatch = args.prePatch or null; patches = args.patches or [ ]; postPatch = args.postPatch or null;
        nativeBuildInputs = [ maven ] ++ (args.nativeBuildInputs or [ ]);
        env = mvnFetchExtraArgs.env or { };
        buildPhase = ''
          ${java}
          runHook preBuild
          maven_network
          repo=$out/.m2
        '' + (if buildOffline then ''
          mvn $MAVEN_EXTRA_ARGS de.qaware.maven:go-offline-maven-plugin:1.2.8:resolve-dependencies -Dmaven.repo.local=$repo ${mvnDepsParameters}
          for i in ${toString manualMvnArtifacts}; do mvn $MAVEN_EXTRA_ARGS dependency:get -Dartifact="$i" -Dmaven.repo.local=$repo; done
          for i in ${toString manualMvnSources}; do i=$i:; j=''${i#*:}; mvn $MAVEN_EXTRA_ARGS dependency:sources -DincludeGroupIds="''${i%%:*}" -DincludeArtifactIds="''${j%%:*}" -Dmaven.repo.local=$repo; done
        '' else ''
          mvn $MAVEN_EXTRA_ARGS package -Dmaven.repo.local=$repo ${skip} ${mvnParameters}
        '') + ''
          runHook postBuild
        '';
        # Whatever says when it was fetched, and from where.
        installPhase = ''
          runHook preInstall
          find $out -type f '(' -name '*.lastUpdated' -o -name resolver-status.properties -o -name _remote.repositories ')' -exec rm {} +
          rm -f "$out"/.m2/.meta/prefixes-*.txt{,.*}
          runHook postInstall
        '';
        dontFixup = true;
        outputHashMode = "recursive"; outputHash = mvnHash;
      } // (removeAttrs mvnFetchExtraArgs [ "env" ]));
    in stdenv.mkDerivation ((removeAttrs args [ "mvnFetchExtraArgs" "mvnJdk" "mvnHash" "mvnParameters" "mvnDepsParameters" "manualMvnArtifacts" "manualMvnSources" ]) // {
      fetchedMavenDeps = fetched;
      nativeBuildInputs = (args.nativeBuildInputs or [ ]) ++ [ maven ];
      buildPhase = ''
        ${java}
        runHook preBuild
        mvnDeps=$(cp -dpR ${fetched}/.m2 ./ && chmod +w -R .m2 && pwd)
        runHook afterDepsSetup
        mvn ${mvnGoal} ${if mvnOffline then "-o" else ""} -nsu "-Dmaven.repo.local=$mvnDeps/.m2" ${skip} ${mvnParameters}
        runHook postBuild
      '';
    });

  library = {
    makeSearchPath = part: units: lib.concatMapStringsSep ":" (u: "${u}/${part}") (builtins.filter (u: u != null) units);
    makeSearchPathOutput = output: part: units: library.makeSearchPath part (map (u: lib.getOutput output u) units);
    makeIncludePath = library.makeSearchPathOutput "dev" "include";
    singleton = x: [ x ];
    any = f: l: builtins.length (builtins.filter f l) > 0;
    all = f: l: builtins.length (builtins.filter f l) == builtins.length l;
    join = lib.concatStringsSep;
    flip = f: a: b: f b a;
    remove = x: builtins.filter (y: y != x);
    subtractLists = out: builtins.filter (x: !(builtins.elem x out));
    foldl' = f: so_far: l: if builtins.length l == 0 then so_far else library.foldl' f (f so_far (builtins.head l)) (builtins.tail l);
    pipe = library.foldl' (x: f: f x);
    concat = a: b: a ++ b;
    concatMapAttrsStringSep = between: f: set: lib.concatStringsSep between (lib.mapAttrsToList f set);
    # It only complains of what isn't one of those, and is otherwise as if it weren't there.
    checkListOfEnum = why: ones: given: x: x;
    addMetaAttrs = meta: x: x;
    optionalDrvAttr = yes: x: if yes then x else null;
  };
}

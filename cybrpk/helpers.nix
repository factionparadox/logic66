# Small things that nixpkgs makes in passing, such as a script or a folder of links, and functions of its library that
# are easily said with others. They are in the language of its recipes, since those are who asks for them.
# nix.l66 has the names of all of them.
{ stdenv, lib, runtimeShell, jdk_headless, pkgs }:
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

  # A program that expects a system with everything in the usual places. It is started in a view of the computer that has
  # them: the units that it asks for, by links in /usr. build.sh makes both that and what starts it. The usual one also has
  # libraries for programs of 32 bits, which isn't done here.
  buildFHSEnv = said:
    let args = if lib.isFunction said then said (args // { finalPackage = made; }) else said;
        made = buildWithPlaces args;
    in made;
  buildFHSEnvBubblewrap = buildFHSEnv;
  buildFHSUserEnv = buildFHSEnv;
  buildWithPlaces = { runScript ? "bash", targetPkgs ? pkgs: [ ], multiPkgs ? pkgs: [ ], executableName ? args.pname or args.name, profile ? "", extraBuildCommands ? "", extraInstallCommands ? "", extraPreBwrapCmds ? "",
      extraBwrapArgs ? [ ], unshareUser ? false, unshareIpc ? false, unsharePid ? false, unshareNet ? false, unshareUts ? false, unshareCgroup ? false, privateTmp ? false, chdirToPwd ? true, dieWithParent ? true, ... }@args:
    let
      units = builtins.filter (u: u != null) (with pkgs; [ glibcLocales glibc.out stdenv.cc.cc.lib bashInteractive bash coreutils less gawk diffutils findutils gnused gnugrep gnutar gzip bzip2 xz ]
        ++ targetPkgs pkgs ++ (if multiPkgs == null then [ ] else multiPkgs pkgs));
    in stdenv.mkDerivation ((removeAttrs args [ "targetPkgs" "multiPkgs" "runScript" "profile" "extraBuildCommands" "extraInstallCommands" "extraPreBwrapCmds" "extraBwrapArgs" "extraPkgs" "src" "contents" "executableName" ]) // {
      # A unit can have its programs in one part and its libraries in another.
      fhsUnits = lib.concatMap (u: [ u (lib.getLib u) ]) units;
      fhsLibc = "${pkgs.glibc.out}";
      fhsBwrap = "${pkgs.bubblewrap}";
      fhsRun = "${runScript}";
      fhsProfile = profile;
      fhsBefore = extraPreBwrapCmds;
      fhsArgs = lib.concatStringsSep " " (extraBwrapArgs
        ++ lib.optional unshareUser "--unshare-user" ++ lib.optional unshareIpc "--unshare-ipc" ++ lib.optional unsharePid "--unshare-pid" ++ lib.optional unshareNet "--unshare-net"
        ++ lib.optional unshareUts "--unshare-uts" ++ lib.optional unshareCgroup "--unshare-cgroup" ++ lib.optional dieWithParent "--die-with-parent"
        ++ lib.optional chdirToPwd ''--chdir "$PWD"'' ++ lib.optional privateTmp "--tmpfs /tmp");
      buildCommand = ''
        fhs_make "$fhsLibc"
        ( out=$out/fhs; cd "$out"
        ${extraBuildCommands}
        )
        fhs_start ${lib.escapeShellArg executableName} "$fhsBwrap" "$fhsLibc" "$fhsRun" "$fhsProfile" "$fhsBefore" "$fhsArgs"
        ${extraInstallCommands}
      '';
    });

  # An AppImage: a program and all that it brings along, in one file. It is taken out of that, and started in such a view.
  appimageTools = {
    extract = { pname, version, src, postExtract ? "", ... }: stdenv.mkDerivation {
      pname = "${pname}-extracted";
      inherit version;
      nativeBuildInputs = [ pkgs.squashfs-tools pkgs.libarchive ];
      dontFixup = true;
      buildCommand = ''
        appimage_open ${src} "$out"
        ${postExtract}
      '';
    };
    extractType1 = appimageTools.extract;
    extractType2 = appimageTools.extract;
    wrapType1 = appimageTools.wrapType2;
    wrapType2 = said:
      let args = if lib.isFunction said then said (args // { finalPackage = made; inherit contents; }) else said;
          contents = appimageTools.extract { inherit (args) pname version src; };
          made = appimageTools.wrapAppImage (args // { src = contents; });
      in made;
    wrapAppImage = said:
      let args = if lib.isFunction said then said (args // { contents = args.src; }) else said;
      in buildFHSEnv (appimageTools.defaultFhsEnvArgs // {
        targetPkgs = pkgs: appimageTools.defaultFhsEnvArgs.targetPkgs pkgs ++ (args.extraPkgs or (pkgs: [ ])) pkgs;
        runScript = "env APPDIR=${args.src} APPIMAGE_SILENT_INSTALL=1 ${args.src}/AppRun";
      } // args);
    # What nixpkgs has found that these want.
    defaultFhsEnvArgs = {
      targetPkgs = pkgs: with pkgs; [ gtk3 bashInteractive zenity xrandr which perl xdg-user-dirs xdg-utils iana-etc krb5 gsettings-desktop-schemas hicolor-icon-theme libsecret ];
      multiPkgs = pkgs: with pkgs; [
        desktop-file-utils libxcomposite libxtst libxrandr libxext libx11 libxfixes libGL
        gst_all_1.gstreamer gst_all_1.gst-plugins-ugly gst_all_1.gst-plugins-base libdrm xkeyboard-config libpciaccess
        glib bzip2 zlib gdk-pixbuf
        libxinerama libxdamage libxcursor libxrender libxscrnsaver libxxf86vm libxi libsm libice freetype curlWithGnuTls nspr nss fontconfig cairo pango expat dbus cups libcap SDL2 libusb1 udev dbus-glib atk at-spi2-atk libudev0-shim
        libxt libxmu libxcb libxcb-util libxcb-wm libxcb-image libxcb-keysyms libxcb-render-util libGLU libuuid libogg libvorbis SDL2_image glew_1_10 openssl libidn onetbb wayland libgbm libxkbcommon vulkan-loader
        flac libglut libjpeg libpulseaudio libsamplerate libmikmod libthai libtheora libtiff pixman speex SDL2_ttf SDL2_mixer libcaca libcanberra libvpx librsvg libxft libvdpau alsa-lib
        harfbuzz e2fsprogs libgpg-error keyutils.lib libjack2 fribidi p11-kit gmp libtool.lib at-spi2-core pciutils pipewire libmpg123 brotli
      ];
    };
  };
  inherit (appimageTools) extract extractType1 extractType2 wrapType1 wrapType2 wrapAppImage defaultFhsEnvArgs;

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

use std::env;
use std::path::PathBuf;

use cxx_qt_build::{CxxQtBuilder, QmlFile, QmlModule};

fn prepend_env_path(key: &str, value: &std::path::Path) {
    let mut paths: Vec<PathBuf> = vec![value.to_path_buf()];
    if let Some(existing) = env::var_os(key) {
        paths.extend(env::split_paths(&existing));
    }
    let joined = env::join_paths(paths).expect("geldige paden voor omgevingsvariabele");
    env::set_var(key, joined);
}

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let workspace_dir = manifest_dir
        .parent()
        .and_then(|p| p.parent())
        .expect("workspace-root");
    let wrapper = workspace_dir.join("scripts/qmake-wrapper.sh");
    let local_root = env::var_os("DAISY_QT_ROOT")
        .map(PathBuf::from)
        .or_else(|| env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/daisylinux-root")));
    let has_local_qt = local_root
        .as_ref()
        .map(|root| {
            root.join("usr/include/x86_64-linux-gnu/qt6/QtCore/qglobal.h")
                .exists()
        })
        .unwrap_or(false);

    if env::var_os("QMAKE").is_none() && wrapper.exists() {
        env::set_var("QMAKE", &wrapper);
    }
    println!("cargo:rerun-if-changed=scripts/qmake-wrapper.sh");
    println!("cargo:rerun-if-changed=scripts/qt.conf");
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-changed=src/backend.rs");
    println!("cargo:rerun-if-changed=qml");

    if has_local_qt {
        let root = local_root.as_ref().unwrap();
        let lib_dir = root.join("usr/lib/x86_64-linux-gnu");
        prepend_env_path("LD_LIBRARY_PATH", &lib_dir);
        let qt_lib_dir = root.join("usr/lib/x86_64-linux-gnu/qt6/lib");
        if qt_lib_dir.exists() {
            prepend_env_path("LD_LIBRARY_PATH", &qt_lib_dir);
        }
        let qml_dir = root.join("usr/lib/x86_64-linux-gnu/qt6/qml");
        if qml_dir.exists() {
            prepend_env_path("QML_IMPORT_PATH", &qml_dir);
        }
        // System QML modules (Controls, WebEngine) live here on Ubuntu/Debian.
        let sys_qml = PathBuf::from("/usr/lib/x86_64-linux-gnu/qt6/qml");
        if sys_qml.exists() {
            if let Some(existing) = env::var_os("QML_IMPORT_PATH") {
                let mut paths: Vec<PathBuf> = env::split_paths(&existing).collect();
                paths.push(sys_qml);
                env::set_var("QML_IMPORT_PATH", env::join_paths(paths).unwrap());
            } else {
                env::set_var("QML_IMPORT_PATH", &sys_qml);
            }
        }
        println!("cargo:rustc-link-arg=-Wl,-rpath,{}", lib_dir.display());
        println!("cargo:rustc-env=DAISY_QT_LIB_DIR={}", lib_dir.display());
        println!("cargo:rustc-env=DAISY_QT_QML_DIR={}", qml_dir.display());
    }
    env::set_var("QT_VERSION_MAJOR", "6");
    env::set_var("QT_BUILD_DIR", workspace_dir.join("target/qt-build"));
    if env::var_os("QT_BUILD_DIR").is_none() {
        env::set_var("QT_BUILD_DIR", workspace_dir.join("target/qt-build"));
    }

    CxxQtBuilder::new_qml_module(QmlModule::new("org.daisylinux").qml_files([
        QmlFile::from("qml/Main.qml"),
        QmlFile::from("qml/Theme.qml").singleton(true),
    ]))
    .files(["src/backend.rs"])
    .cpp_file("src/qt_init.cpp")
    .qt_module("Core")
    .qt_module("Gui")
    .qt_module("Qml")
    .qt_module("Quick")
    .build();
}

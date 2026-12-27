mod backend;

use std::process::ExitCode;

use cxx_qt_lib::{QGuiApplication, QQmlApplicationEngine, QQuickStyle, QString, QUrl};

extern "C" {
    fn daisy_enable_shared_gl_context();
}

fn print_help() {
    println!(
        "DaisyLinux {} — toegankelijke offline DAISY 2.02-speler voor Linux\n\n\
         Gebruik: daisyplayer [--version] [--help] [paden...]\n\n\
         Zonder paden opent de grafische applicatie. Paden kunnen mappen of\n\
         ZIP-bestanden met DAISY 2.02-boeken zijn die direct worden geïmporteerd.\n",
        env!("CARGO_PKG_VERSION")
    );
}

fn main() -> ExitCode {
    let mut paths: Vec<String> = Vec::new();
    for arg in std::env::args().skip(1) {
        match arg.as_str() {
            "-h" | "--help" => {
                print_help();
                return ExitCode::SUCCESS;
            }
            "-V" | "--version" => {
                println!("daisyplayer {}", env!("CARGO_PKG_VERSION"));
                return ExitCode::SUCCESS;
            }
            other if other.starts_with('-') => {}
            other => paths.push(other.to_string()),
        }
    }

    // Qt Quick Controls style and QML module lookup paths. The desktop
    // platform theme may otherwise select a broken third-party QML style.
    std::env::set_var("QT_QUICK_CONTROLS_STYLE", "Fusion");
    std::env::set_var("QT_QUICK_CONTROLS_FALLBACK_STYLE", "Fusion");
    // Behoud QML_IMPORT_PATH uit de launcher/AppRun, zodat een gebundelde
    // Qt-runtime altijd zijn eigen QML-modules gebruikt en het systeem alleen
    // als fallback dient.
    let mut qml_paths: Vec<std::path::PathBuf> = Vec::new();
    if let Some(existing) = std::env::var_os("QML_IMPORT_PATH") {
        qml_paths.extend(std::env::split_paths(&existing));
    }
    let mut add_qml_path = |path: std::path::PathBuf| {
        if !qml_paths.iter().any(|existing| existing == &path) {
            qml_paths.push(path);
        }
    };
    if let Some(local) = option_env!("DAISY_QT_QML_DIR") {
        add_qml_path(std::path::PathBuf::from(local));
    }
    let sys_qml = std::path::PathBuf::from("/usr/lib/x86_64-linux-gnu/qt6/qml");
    if sys_qml.exists() {
        add_qml_path(sys_qml);
    }
    if !qml_paths.is_empty() {
        if let Ok(joined) = std::env::join_paths(&qml_paths) {
            std::env::set_var("QML_IMPORT_PATH", joined);
        }
    }
    if let Ok(json) = serde_json::to_string(&paths) {
        std::env::set_var("DAISY_STARTUP_PATHS", json);
    }

    // Moet vóór QGuiApplication gebeuren voor Qt WebEngine (Qt 6.8).
    unsafe {
        daisy_enable_shared_gl_context();
    }

    let mut app = QGuiApplication::new();
    if let Some(mut app) = app.as_mut() {
        app.as_mut()
            .set_application_name(&QString::from("daisyplayer"));
        app.as_mut()
            .set_application_display_name(&QString::from("DaisyLinux"));
        app.as_mut()
            .set_application_version(&QString::from(env!("CARGO_PKG_VERSION")));
        app.as_mut()
            .set_organization_name(&QString::from("DaisyLinux"));
        app.as_mut()
            .set_organization_domain(&QString::from("daisylinux.local"));
        QGuiApplication::set_desktop_file_name(&QString::from("daisyplayer"));
    }
    // Configure the style after QGuiApplication creation: the desktop platform
    // theme can otherwise override it with an incompatible QML style.
    QQuickStyle::set_style(&QString::from("Fusion"));
    let mut engine = QQmlApplicationEngine::new();
    if let Some(engine) = engine.as_mut() {
        engine.load(&QUrl::from("qrc:/qt/qml/org/daisylinux/qml/Main.qml"));
    }
    let code = match app.as_mut() {
        Some(app) => app.exec(),
        None => 1,
    };
    if code == 0 {
        ExitCode::SUCCESS
    } else {
        ExitCode::from((code & 0xff) as u8)
    }
}

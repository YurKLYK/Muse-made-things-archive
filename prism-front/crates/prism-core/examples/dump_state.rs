//! Debug helper: print the state Prism Front would show, as JSON.
//!
//! Usage: `cargo run -p prism-core --example dump_state`
//! (honours PRISM_DATA_DIR / PRISM_BIN like the app does)

fn main() {
    match prism_core::PrismPaths::discover().and_then(|p| p.load_state()) {
        Ok(state) => println!(
            "{}",
            serde_json::to_string_pretty(&state).expect("state is serializable")
        ),
        Err(e) => {
            eprintln!("{e}");
            std::process::exit(1);
        }
    }
}

//! A mod without a game on a named pipe, to try the app: `cargo run --example fake_mod -- \\.\pipe\some_name [v0.10]`.
//! The name is required, so that it never takes the pipe of the real mod by accident.

#[path = "../tests/fake_mod/mod.rs"]
mod fake_mod;

#[cfg(windows)]
#[tokio::main(flavor = "current_thread")]
async fn main() -> std::io::Result<()> {
    use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
    let name = std::env::args().nth(1).expect("give a pipe name");
    assert_ne!(name, s6_core::transport::pipe::DEFAULT_NAME, "that is the pipe of the real mod");
    let game = fake_mod::FakeMod::new(std::env::args().nth(2).is_none());
    let server = tokio::net::windows::named_pipe::ServerOptions::new().first_pipe_instance(true).max_instances(1).create(&name)?;
    let mut pipe = BufReader::new(server);
    println!("listening on {name}");
    loop {
        pipe.get_mut().connect().await?;
        let mut line = String::new();
        while pipe.read_line(&mut line).await.unwrap_or(0) > 0 {
            let req: serde_json::Value = serde_json::from_str(&line).unwrap_or_default();
            let cmd = req["cmd"].as_str().unwrap_or("");
            if cmd != "get_state" {
                println!("{}", line.trim());
            }
            let reply = match game.answer(cmd, &req["args"]) {
                Ok(data) => serde_json::json!({ "ok": true, "id": req["id"], "data": data }),
                Err(why) => serde_json::json!({ "ok": false, "id": req["id"], "error": why }),
            };
            let _ = pipe.get_mut().write_all((reply.to_string() + "\n").as_bytes()).await;
            line.clear();
        }
        pipe.get_mut().disconnect()?;
    }
}

#[cfg(not(windows))]
fn main() {
    println!("named pipes exist on Windows only");
}

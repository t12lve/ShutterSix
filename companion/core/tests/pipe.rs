//! The real pipe client against a fake mod. Each test has its own pipe name: never the one of the game.
#![cfg(windows)]

use s6_core::protocol::LinkError;
use s6_core::transport::{pipe::NamedPipe, Patience, Transport};
use serde_json::{json, Value};
use std::time::Duration;
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::net::windows::named_pipe::{ClientOptions, NamedPipeServer, ServerOptions};

const QUICK: Patience = Patience { connect: Duration::from_millis(300), answer: Duration::from_millis(600) };

fn name(test: &str) -> String {
    format!(r"\\.\pipe\s6_companion_test_{}_{test}", std::process::id())
}

fn server(name: &str) -> NamedPipeServer {
    ServerOptions::new().first_pipe_instance(true).max_instances(1).create(name).unwrap()
}

async fn request(pipe: &mut BufReader<NamedPipeServer>) -> Value {
    let mut line = String::new();
    pipe.read_line(&mut line).await.unwrap();
    assert!(line.ends_with('\n') && line.matches('\n').count() == 1);
    serde_json::from_str(&line).unwrap()
}

/// The client closes after each answer: this read ends.
async fn gone(pipe: &mut BufReader<NamedPipeServer>) {
    let mut rest = String::new();
    let _ = pipe.read_line(&mut rest).await;
    assert!(rest.is_empty(), "a second request on the same connection: {rest}");
    pipe.get_mut().disconnect().unwrap();
}

#[tokio::test]
async fn one_line_out_one_line_back_even_in_pieces() {
    let name = name("pieces");
    let mut pipe = BufReader::new(server(&name));
    let mod_side = tokio::spawn(async move {
        for _ in 0..2 {
            pipe.get_mut().connect().await.unwrap();
            let req = request(&mut pipe).await;
            assert_eq!(req["cmd"], "ping");
            assert_eq!(req["args"]["note"], "two\nlines, é");
            let reply = json!({ "ok": true, "id": req["id"], "data": { "version": "0.10.0", "long": "x".repeat(20_000) } });
            for part in (reply.to_string() + "\n").into_bytes().chunks(7_001) {
                pipe.get_mut().write_all(part).await.unwrap();
                tokio::time::sleep(Duration::from_millis(5)).await;
            }
            gone(&mut pipe).await;
        }
    });
    let link = NamedPipe::new(name);
    for _ in 0..2 {
        let data = link.call("ping", json!({ "note": "two\nlines, é" }), Patience::COMMAND).await.unwrap();
        assert_eq!(data["version"], "0.10.0");
        assert_eq!(data["long"].as_str().unwrap().len(), 20_000);
    }
    mod_side.await.unwrap();
}

#[tokio::test]
async fn no_game_is_offline() {
    let link = NamedPipe::new(name("nobody"));
    assert_eq!(link.call("ping", json!({}), QUICK).await, Err(LinkError::Offline));
}

#[tokio::test]
async fn another_client_is_busy_then_the_turn_comes() {
    let name = name("busy");
    let pipe = server(&name);
    let other = ClientOptions::new().open(&name).unwrap();
    pipe.connect().await.unwrap();
    let link = NamedPipe::new(name);
    assert_eq!(link.call("ping", json!({}), QUICK).await, Err(LinkError::Busy));

    let waiting = tokio::spawn(async move { link.call("ping", json!({}), Patience::COMMAND).await });
    tokio::time::sleep(Duration::from_millis(100)).await;
    drop(other);
    pipe.disconnect().unwrap();
    let mut pipe = BufReader::new(pipe);
    pipe.get_mut().connect().await.unwrap();
    let id = request(&mut pipe).await["id"].clone();
    let reply = json!({ "ok": true, "id": id, "data": {} }).to_string() + "\n";
    pipe.get_mut().write_all(reply.as_bytes()).await.unwrap();
    assert_eq!(waiting.await.unwrap(), Ok(json!({})));
}

#[tokio::test]
async fn silence_garbage_and_no() {
    let name = name("bad");
    let mut pipe = BufReader::new(server(&name));
    let mod_side = tokio::spawn(async move {
        let answers = [
            None,
            Some("{nope\n"),
            Some("{\"ok\":false,\"data\":{\"error\":\"no pipe\"}}\n"),
            Some("{\"ok\":true,\"id\":999999}\n"),
        ];
        for answer in answers {
            pipe.get_mut().connect().await.unwrap();
            request(&mut pipe).await;
            if let Some(text) = answer {
                pipe.get_mut().write_all(text.as_bytes()).await.unwrap();
            }
            gone(&mut pipe).await;
        }
    });
    let link = NamedPipe::new(name);
    let patient = Patience { connect: Duration::from_secs(2), ..QUICK };
    assert_eq!(link.call("a", json!({}), patient).await, Err(LinkError::Timeout));
    assert!(matches!(link.call("b", json!({}), patient).await, Err(LinkError::Broken(_))));
    assert_eq!(link.call("c", json!({}), patient).await, Err(LinkError::Refused("no pipe".into())));
    assert!(matches!(link.call("d", json!({}), patient).await, Err(LinkError::Broken(_))));
    mod_side.await.unwrap();
}

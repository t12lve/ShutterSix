//! The lines that a preset sends to the mod: `cargo run --example commands -- rembrandt [variant]`.

#[path = "../tests/fake_mod/mod.rs"]
mod fake_mod;

use s6_core::engine::{Abilities, Engine, PLAYER};
use s6_core::preset::{builtins, Mix};
use serde_json::json;

#[tokio::main(flavor = "current_thread")]
async fn main() {
    let id = std::env::args().nth(1).expect("give the id of a preset");
    let v: usize = std::env::args().nth(2).map_or(0, |v| v.parse().expect("variant: 0, 1, 2..."));
    let layers = &builtins().iter().find(|p| p.id == id).expect("no such preset").layers;
    let mix = Mix {
        shot: layers.shot.get(v).cloned(),
        cast: layers.cast.get(v).cloned(),
        act: layers.act.get(v).cloned(),
        light: layers.light.get(v).cloned(),
    };
    let game = fake_mod::FakeMod::new(true);
    let abilities = Abilities::read(&game.answer("set_actor", &json!({ "catalog": true })).unwrap());
    let engine = Engine { link: &game, abilities: &abilities };
    let before = engine.before().await.unwrap();
    game.log.lock().unwrap().clear();
    engine.apply(&mix, PLAYER, &before).await.unwrap();
    for (cmd, args) in game.log.lock().unwrap().iter() {
        println!("{}", json!({ "cmd": cmd, "args": args }));
    }
}

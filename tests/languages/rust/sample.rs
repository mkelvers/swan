//! Shapes, written to use many parts of Rust.

use std::collections::HashMap;
use std::fmt::{self, Display};

const LIMIT: usize = 1_000;
static GREETING: &str = "漢字 é \"quoted\" \u{1F44D}";

/// A shape with a name.
#[derive(Debug, Clone, PartialEq)]
pub enum Shape<'a> {
    Circle { radius: f64 },
    Named(&'a str, Box<Shape<'a>>),
    Empty,
}

/* Block comments /* can be nested */ in Rust. */
trait Area {
    fn area(&self) -> f64;

    fn is_large(&self) -> bool {
        self.area() > 1.5e3
    }
}

impl<'a> Area for Shape<'a> {
    fn area(&self) -> f64 {
        match self {
            Self::Circle { radius } => std::f64::consts::PI * radius.powi(2),
            Shape::Named(_, inner) => inner.area(),
            Shape::Empty => 0.0,
        }
    }
}

impl Display for Shape<'_> {
    fn fmt(&self, out: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(out, "{:.2}", self.area())
    }
}

macro_rules! square {
    ($value:expr) => {
        $value * $value
    };
}

fn count<T, I>(items: I) -> HashMap<T, usize>
where
    T: std::hash::Hash + Eq,
    I: IntoIterator<Item = T>,
{
    let mut counts = HashMap::new();

    for item in items.into_iter().take(LIMIT) {
        *counts.entry(item).or_insert(0) += 1;
    }

    counts
}

fn main() {
    let raw = r#"a "raw" string"#;
    let bytes = b"bytes\n";
    let quote = '\'';
    let shape = Shape::Named("round", Box::new(Shape::Circle { radius: 2.0 }));
    let parsed = "12".parse::<i32>().unwrap_or_default();

    'outer: loop {
        for (i, letter) in raw.chars().enumerate() {
            if letter == quote || i >= 0x0F {
                break 'outer;
            }
        }

        break;
    }

    let total = count(bytes.iter().map(|byte| byte & 1)).len();
    println!("{GREETING} {shape} {} {} {parsed}", shape.is_large(), square!(total));
}

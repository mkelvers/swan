//! Written to use many parts of Rust.
#![allow(dead_code)]

use std::collections::{self, HashMap};
use std::fmt::{Display, Formatter, Result as FormatResult};

/// The most that fits. It isn't much.
const LIMIT: usize = 1_000;
static mut COUNT: u32 = 0xff_u32;

/* A shape has /* really */
   an area. */
#[derive(Debug, Clone, PartialEq)]
pub enum Shape<'a> {
    Circle { radius: f64 },
    Named(&'a str, Box<Shape<'a>>),
    Empty,
}

pub trait Area {
    const SIDES: u8 = 4;
    type Unit;

    fn area(&self) -> f64;
}

impl<'a> Area for Shape<'a> {
    type Unit = f64;

    fn area(&self) -> f64 {
        match self {
            Self::Circle { radius } if *radius > 0.0 => std::f64::consts::PI * radius.powi(2),
            Shape::Named(_, inner) => inner.area(),
            Shape::Circle { .. } | Shape::Empty => 1.5e-3,
        }
    }
}

impl Display for Shape<'_> {
    fn fmt(&self, formatter: &mut Formatter<'_>) -> FormatResult {
        write!(formatter, "{:.2} \"quoted\" \u{1F44D}", self.area())
    }
}

macro_rules! largest {
    ($first:expr $(, $rest:expr)*) => {{
        let mut most = $first;
        $(if $rest > most { most = $rest; })*
        most
    }};
}

fn longest<'a, T>(words: &'a [T]) -> Option<&'a T>
where
    T: AsRef<str> + ?Sized + 'static,
{
    words.iter().max_by_key(|word| word.as_ref().len())
}

async fn load(path: &str) -> Result<Vec<u8>, Box<dyn std::error::Error>> {
    let bytes = std::fs::read(path)?;
    let mut words: HashMap<char, i32> = collections::HashMap::new();
    let letter = 'x';
    let quote = '\'';
    let raw = r#"a "raw" \ string"#;

    'outer: loop {
        for (i, byte) in bytes.iter().enumerate() {
            if i >= LIMIT || byte == &b'\n' {
                break 'outer;
            }

            *words.entry(*byte as char).or_insert(0) += 1;
        }

        while let Some(word) = raw.split(' ').next() {
            unsafe { COUNT += word.len() as u32 };
            continue 'outer;
        }
    }

    println!("漢字 {letter}{quote} {}", largest!(1, 2, 3));
    let numbers = "1 2".split(' ').map(str::parse::<i32>).collect::<Result<Vec<_>, _>>()?;
    assert_eq!(numbers.len(), 2, "wrong");

    Ok(bytes)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn is_empty() {
        let shape = Shape::Empty;
        assert!(true && !false && shape == Shape::Empty);
    }
}

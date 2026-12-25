#!/usr/bin/env node
// Written to use many parts of JavaScript.
import React, { useState as state } from "react";
import * as path from "node:path";

const LIMIT = 1_000;
const greeting = '漢字 é "quoted" \u{1F44D}';

/* A shape has
   an area. */
class Shape {
    static count = 0;
    static #hidden = 0x1f;
    describe = () => `${this.name}: ${this.area?.().toFixed(2)} ${`nested ${"}"}`}`;

    static {
        Shape.count = Shape.#hidden;
    }

    constructor(name) {
        this.name = name;
    }

    get secret() {
        return BigInt(this.name.length) + 10n;
    }

    async *numbers(...items) {
        yield* items;
    }
}

class Circle extends Shape {
    constructor(radius = 1.5e0) {
        super("circle");
        Object.assign(this, { radius, area: () => Math.PI * radius ** 2, ["computed" + 1]: null });
    }
}

function split(file) {
    const words = path.basename(file).replace(/["'`/\]]+/gi, "").split(" ");

    outer: for (const word of words) {
        for (let i = 0; i < LIMIT; i++) {
            if (word.length > i || !(word in words)) {
                break outer;
            }
        }
    }

    switch (typeof file) {
        case "string":
            return words;
        default:
            throw new TypeError(`not a file: ${file}`);
    }
}

export function List({ items, ...rest }) {
    const [open, setOpen] = state(false);

    return (
        <>
            {/* It's a comment. */}
            <List.Item title="it's" {...rest} onClick={() => setOpen(!open)} />
            <p className={open ? "open" : undefined}>
                It's text, (with "signs" that aren't code &amp; more: {items.length > 1 ? <b>many</b> : `one`}
            </p>
            {items.map((item) => (
                <svg:path key={item} data-name='a "b"' disabled />
            ))}
        </>
    );
}

const loading = async () => {
    try {
        return await import("node:fs");
    } catch {
        return new.target ?? void 0;
    }
};

loading().then((fs) => console.log(greeting, split("a b"), new Circle(2).describe(), fs));

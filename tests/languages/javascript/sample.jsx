#!/usr/bin/env node
// Written to use many parts of JavaScript, and of JSX.
"use strict";

import React, { useState as useValue } from "react";
import * as path from "node:path";
import data from "./data.json" with { type: "json" };

const LIMIT = 1_000;
let greeting = '漢字 é "quoted" \u{1F44D}';
var big = 10n ** 3n, hex = 0xff, half = .5e-3;

/* A shape has
   an area. */
class Shape extends Base {
    static count = 0;
    #secret = [1, , 3];
    describe = () => `${this.name}: ${this.area?.().toFixed(2) ?? `none ${"}"}`}`;

    static {
        Shape.count = null;
    }

    constructor({ name = "shape", ...rest }) {
        super(rest);
        this.name = name;
    }

    get secret() {
        return this.#secret;
    }

    set secret(value) {
        this.#secret ||= value;
    }

    async *load(...files) {
        for await (const file of files) {
            yield* (await import(file)).default;
        }
    }
}

export function find(words) {
    outer: for (const word of words) {
        for (let i = 0; i < LIMIT; i++) {
            if (word.length > i || !(word in data)) {
                break outer;
            } else if (/["'`/\]]+/gi.test(word)) {
                continue;
            }
        }
    }

    do {
        words.pop();
    } while (words.length);

    switch (typeof words) {
        case "object":
            return void 0;
        default:
            throw new TypeError(`${words} isn't right`);
    }
}

const Item = ({ name, children }) => (
    <li className="item" data-name={name} {...children}>
        {name} isn't &amp; {/* a comment */}
        <Icons.Star size={12} filled />
    </li>
);

export default function List({ items }) {
    const [open, setOpen] = useValue(false);

    try {
        return (
            <>
                <button onClick={() => setOpen(!open)}>{open ? "Close" : 'Open'}</button>
                {items.map((item) => <Item key={item.id} name={`#${item.id}`}>text</Item>)}
            </>
        );
    } catch {
        debugger;
    } finally {
        delete items[0];
    }
}

document.title = path.join("a", greeting, `${big}${hex}${half}${React.version}`);

// Written to use many parts of TypeScript with JSX.
import { useState, type ReactNode } from "react";
import * as icons from "./icons";

interface Props<Item extends { id: number }> {
    readonly items: Item[];
    title?: string;
    render(item: Item): ReactNode;
}

type Size = "small" | "large" | `${number}px`;

enum Mode {
    Closed,
    Open = 1,
}

const LIMIT = 10 as const;

export function List<Item extends { id: number }>({ items, title = "漢字", render }: Props<Item>) {
    const [mode, setMode] = useState<Mode>(Mode.Closed);
    const shown = items.slice(0, LIMIT)!;

    if (shown.length === 0) {
        return null;
    }

    return (
        <section aria-label={title} className="list" hidden={mode !== Mode.Open}>
            {/* The title isn't always there. */}
            <h1>{title} &amp; more</h1>
            <icons.Star size={"large" satisfies Size} />
            {shown.map((item) => (
                <li key={item.id}>{render(item)}</li>
            ))}
            <button onClick={() => setMode((old) => (old ? Mode.Closed : Mode.Open))} disabled>
                Don't open
            </button>
            <></>
        </section>
    );
}

const first = <T,>(values: T[]): T | undefined => values[0];

export abstract class Store<T = string> {
    private static count = 0x1f;

    constructor(protected value?: T) {
        Store.count++;
    }

    get(): T {
        return this.value as T;
    }
}

export default first;

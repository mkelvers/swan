// Written to use many parts of TSX.
import { useState, type ReactNode } from "react";

interface Props<T> {
    readonly items: T[];
    title?: string;
    render(item: T): ReactNode;
}

const LIMIT = 1_000;

// A generic arrow function needs the comma here.
const first = <T,>(items: T[]): T | undefined => items[0];

export function List<T extends { id: number }>({ items, title = "It's", render }: Props<T>) {
    const [open, setOpen] = useState<boolean>(false);
    const shown = items.filter((item): item is T => item.id < LIMIT);

    return (
        <>
            {/* It's a comment. */}
            <List.Header<string> title={`${title} (${shown.length})`} {...{ open }} />
            <button type="button" aria-label='say "hi"' disabled={!open} onClick={() => setOpen(!open)}>
                It's text, (with "signs" that aren't code &amp; more: {shown.length > 1 ? <b>many</b> : null}
            </button>
            {shown.map((item) => (
                <li key={item.id}>{render(item as T)}</li>
            ))}
        </>
    );
}

List.Header = ({ title }: { title: string; open?: boolean }) => <h1 className="title">{title}</h1>;

export default () => <List items={[{ id: 1 }]} render={(item) => first([item])!.id satisfies number} />;

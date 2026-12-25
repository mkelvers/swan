// Written to use many parts of TypeScript.
import type { Stats } from "node:fs";
import * as path from "node:path";

const LIMIT = 1_000;
const greeting = '漢字 é "quoted" \u{1F44D}';

/* A shape has
   an area. */
interface Shape<Name extends string = string> {
    readonly name: Name;
    note?: `${Uppercase<Name>}!`;
    area(): number;
}

type Keys<T> = { [K in keyof T]?: T[K] extends (infer U)[] ? U : never };

abstract class Base implements Shape {
    static count = 0;
    #secret = 0x1f;

    constructor(public readonly name: string) {
        Base.count++;
    }

    abstract area(): number;

    get secret(): bigint {
        return BigInt(this.#secret) + 10n;
    }

    protected describe = (): string => `${this.name}: ${this.area().toFixed(2)} ${`nested ${"}"}`}`;

    print(): void {
        console.log(this.describe());
    }
}

class Circle extends Base {
    constructor(private radius: number) {
        super("circle");
    }

    override area(): number {
        return Math.PI * this.radius ** 2;
    }
}

enum Color {
    Red = 1,
    Green,
}

declare function missing(value: unknown): asserts value is string;

function isShape(value: unknown): value is Shape {
    return typeof value === "object" && value !== null && "area" in value;
}

function* numbers<T extends number>(...items: T[]): Generator<T> {
    yield* items;
}

async function load(file: string, stats?: Stats): Promise<Keys<Circle> | undefined> {
    const words = path.basename(file).replace(/["'`/\]]+/gi, "").split(" ");

    outer: for (const word of words) {
        for (let i = 0; i < LIMIT; i++) {
            if (word.length > i || stats?.size) {
                break outer;
            }
        }
    }

    try {
        return await import(file);
    } catch (error) {
        return undefined;
    }
}

const circle = new Circle(1.5e0);
circle.print();
console.log(greeting, isShape(circle), [...numbers(1, 2)], Color.Green, circle.secret);
load("a b").then((value) => console.log(value satisfies object | undefined, circle!.name as string));

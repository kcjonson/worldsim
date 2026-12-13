# ECS Design Patterns

**Status:** Active
**Created:** 2025-12-07
**Last Updated:** 2025-12-07

---

## Overview

This document describes design patterns used in our ECS implementation beyond the basics covered in [C++ Coding Standards](./cpp-coding-standards.md#entity-component-system-ecs).

---

## Polymorphic Data with std::variant

### The Problem

ECS components should be pure data (POD structs) for cache-friendly storage. But some components need to hold different data types based on a category:

**Bad approach - Union of all fields:**
```cpp
// Don't do this - confusing which fields apply to which type
struct Action {
    std::string kind;

    // Need fulfillment (only used when kind is eat, drink, sleep, or toilet)
    NeedMask needs;
    float restoreAmount;
    float sideEffectAmount;

    // Production (only used when kind is harvest or craft)
    std::string recipeId;
    uint64_t sourceEntityId;

    // Progress (only used when kind is build or repair)
    uint64_t targetEntityId;
    float progressAmount;
};
```

Problems:
- Most fields are unused for any given action type
- Unclear which fields apply when
- Easy to accidentally use wrong fields
- Wastes memory

### The Solution: std::variant

Use `std::variant` to hold type-specific data in a tagged union:

```cpp
// One struct per kind of thing a row acts on - each holds ONLY what its kind needs
struct TakeSource {         // the source a <take> takes from: a harvestable, a pile, or a storage container
    std::string itemDefName;
    uint32_t quantity = 1;
    glm::vec2 sourcePosition{0.0F, 0.0F};
    // ...
};

struct WorkedBlueprint {    // the blueprint a <work> row advances
    uint64_t targetEntityId = 0;
    float skillLevel = 0.0F;
};

// Variant holds exactly one target kind at a time
using ActionRowTarget =
    std::variant<std::monostate, TakeSource, WorkedBlueprint, CraftAtStation, PutReceiver, PackagedThing>;

struct Action {
    ActionState state;
    const ActionValues* values;  // the entry it runs: its effect rows, in the order written
    EffectContext context;       // what the rows read and do not carry (nutrition, sleep quality, ...)
    float duration;
    float elapsed;

    ActionRowTarget rowTarget;  // the target of the one row of the action that acts on one

    [[nodiscard]] bool hasWorkedBlueprint() const {
        return std::holds_alternative<WorkedBlueprint>(rowTarget);
    }
    [[nodiscard]] const WorkedBlueprint& workedBlueprint() const {
        return std::get<WorkedBlueprint>(rowTarget);
    }
};
```

What an action does is not in the variant: it is the entry's effect rows (`<restore>`, `<consume>`, `<take>`, and
the rest), resolved once at load into `ActionValues::effects`, which `ActionSystem` applies through one primitive per
row kind ([Queries and chains](./queries-and-chains.md#primitive-effects)). A row names no target; the chain's `do`
fills `Action::rowTarget` when the action starts, so the variant is engine data, not a list a modder's rows extend.

### Why std::variant is ECS-Idiomatic

1. **No heap allocation** - variant stores data inline (unlike polymorphic pointers)
2. **Cache-friendly** - contiguous memory layout preserved
3. **Type-safe** - compiler enforces correct access
4. **Compile-time exhaustiveness** - `std::visit` ensures all cases handled

### Usage in Systems

**Pattern 1: Check-and-access (simple cases)**
```cpp
bool ActionSystem::applyPut(const Action& action, Inventory& inventory) {
    if (!action.hasPutReceiver()) {
        return refuseWithoutTarget(action, "put");
    }
    const auto& receiver = action.putReceiver();
    // ... move receiver.quantity of receiver.itemDefName into receiver.receiverEntityId
}
```

**Pattern 2: dispatch on a variant of rows**
```cpp
for (const EffectRow& row : action.values->effects) {
    if (const auto* restore = std::get_if<RestoreRow>(&row)) {
        payRestore(index, *restore, restoredAmount(*restore, action.context), action, needs);
    } else if (const auto* consume = std::get_if<ConsumeRow>(&row)) {
        took = applyConsume(*consume, action, inventory);
    } // ... one branch per row kind
}
```

### Adding a target kind

A new effect row kind that acts on a kind of thing no struct holds adds one struct to `ActionRowTarget`, named for that
kind of thing (`TakeSource`, `PutReceiver`, `WorkedBlueprint`, `CraftAtStation`, `PackagedThing`), a
`has...`/`...()` pair on `Action`, the chain runner's start that fills it from the `do` step's target, and a
primitive that refuses (takes nothing, with a warning) when the action carries no such target. A row kind acting on a
kind of thing a struct already holds reuses that struct, as a `<take>` and an `<install>` share `PackagedThing`.

---

## Terminology: Actions vs Effects

### Action
What the colonist is **doing** - the activity itself with timing and state.

- Has a type (Eat, Drink, Sleep, Craft, Build, etc.)
- Has a state machine (Starting → InProgress → Complete)
- Has duration and elapsed time
- May have a target position

### Effect
What **happens** - the action entry's effect rows, applied in the order written: `<restore>` moves a need,
`<consume>` uses up a held unit, `<take>`, `<put>`, `<craft>`, and `<install>` act on the target in the action's
`rowTarget`, `<work>` advances a blueprint, `<spawn>` creates a thing. A row paid at the end applies when the action
completes; one paid along applies as it goes.

---

## Starting an action from its entry

An action starts from its entry resolved at load (`ecs::ActionEntries`), which gives its duration,
interruptability, and effect rows; the chain's `do` sets only the context and target the rows act on:

```cpp
Action started = Action::fromEntry(actionEntries.of(handle));
started.targetPosition = target.position;
started.rowTarget = source; // the TakeSource its <take> row takes from
```

---

## Several needs from one action

An action that moves several needs has a `<restore>` row for each, with a signed amount: a rise stops at 100, a fall
at 0. Drinking restores thirst and drains the bladder:
```xml
<restore need="thirst" amount="100"/>
<restore need="bladder" amount="-15"/>
```

---

## Related Documents

- [C++ Coding Standards](./cpp-coding-standards.md) - Basic ECS overview
- [AI Behavior](../design/game-systems/colonists/ai-behavior.md) - How colonists decide to act
- [Entity Capabilities](../design/game-systems/world/entity-capabilities.md) - How entities fulfill needs
- Source: `libs/sim/ecs/components/Action.h`
- Source: `libs/sim/ecs/systems/ActionSystem.cpp`
